// Kaoke Typing: at which level this process runs (sandboxed, Medium,
// elevated), so that KaokeServer.exe and KaokeDeployer.exe work only at the
// level they are meant for, and the hand-off of an elevated start to the
// desktop shell. Header-only; used by KaokeServer.exe and KaokeDeployer.exe.
// See docs/identity.md, "IPC security".
#pragma once

#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <exdisp.h>
#include <oleauto.h>
#include <string>
#include <vector>
#include <WeaselIPC.h>

#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "oleaut32.lib")
#pragma comment(lib, "uuid.lib")

namespace kaoke {

enum class Level {
  // Medium integrity, or a full token without UAC split (UAC off, built-in
  // Administrator): the user's normal apps run at this level too.
  kNormal,
  // Elevated through UAC (TokenElevationTypeFull): the user's normal apps
  // run un-elevated, with the linked limited token.
  kElevated,
  // AppContainer, or below Medium integrity (e.g. a sandboxed browser
  // process or a low-integrity app).
  kSandboxed,
  // The token could not be read.
  kUnknown,
};

// The level of `token` (opened with TOKEN_QUERY).
inline Level TokenLevel(HANDLE token) {
  const int sandboxed = weasel::TokenSandboxState(token);
  if (sandboxed < 0)
    return Level::kUnknown;
  if (sandboxed > 0)
    return Level::kSandboxed;
  TOKEN_ELEVATION_TYPE type = TokenElevationTypeDefault;
  DWORD len = 0;
  if (!::GetTokenInformation(token, TokenElevationType, &type, sizeof(type),
                             &len))
    return Level::kUnknown;
  return type == TokenElevationTypeFull ? Level::kElevated : Level::kNormal;
}

// The level of this process.
inline Level ProcessLevel() {
  HANDLE token = NULL;
  if (!::OpenProcessToken(::GetCurrentProcess(), TOKEN_QUERY, &token))
    return Level::kUnknown;
  const Level level = TokenLevel(token);
  ::CloseHandle(token);
  return level;
}

// The level of the desktop shell (the process owning GetShellWindow(), i.e.
// Explorer) and whether it runs as this process's user. False if there is
// no shell or its token cannot be read.
inline bool DesktopShell(Level* level, bool* same_user) {
  HWND shell = ::GetShellWindow();
  if (shell == NULL)
    return false;
  DWORD pid = 0;
  ::GetWindowThreadProcessId(shell, &pid);
  if (pid == 0)
    return false;
  HANDLE process = ::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
  if (process == NULL)
    return false;
  bool ok = false;
  HANDLE token = NULL;
  if (::OpenProcessToken(process, TOKEN_QUERY, &token)) {
    std::vector<BYTE> shell_user, me;
    if (weasel::GetTokenUserSid(token, shell_user) &&
        weasel::GetCurrentUserAndSession(me, NULL)) {
      *same_user = ::EqualSid(shell_user.data(), me.data()) != FALSE;
      *level = TokenLevel(token);
      ok = true;
    }
    ::CloseHandle(token);
  }
  ::CloseHandle(process);
  return ok;
}

// Reads the IDispatch property `name` of `object` into `out`.
inline HRESULT DispatchGet(IDispatch* object, const wchar_t* name, VARIANT* out) {
  DISPID id = 0;
  LPOLESTR names[1] = {const_cast<LPOLESTR>(name)};
  HRESULT hr =
      object->GetIDsOfNames(IID_NULL, names, 1, LOCALE_USER_DEFAULT, &id);
  if (FAILED(hr))
    return hr;
  DISPPARAMS none = {NULL, NULL, 0, 0};
  return object->Invoke(id, IID_NULL, LOCALE_USER_DEFAULT,
                        DISPATCH_PROPERTYGET, &none, out, NULL, NULL);
}

// Starts `file` with `params` through the desktop shell's
// Shell.Application.ShellExecute, so the new process gets the shell's token
// (un-elevated), not ours. The way Raymond Chen describes ("How can I launch
// an unelevated process from my elevated process", The Old New Thing): the
// desktop's folder view, from IShellWindows, gives Shell.Application of the
// running Explorer. Called on any thread; initializes COM for itself.
inline bool ShellExecuteThroughShell(const std::wstring& file,
                                     const std::wstring& params) {
  const HRESULT init = ::CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
  bool ok = false;
  IShellWindows* windows = NULL;
  IDispatch* desktop = NULL;
  IServiceProvider* provider = NULL;
  IShellBrowser* browser = NULL;
  IShellView* view = NULL;
  IDispatch* folder_view = NULL;
  IDispatch* shell = NULL;
  do {
    if (FAILED(::CoCreateInstance(CLSID_ShellWindows, NULL, CLSCTX_ALL,
                                  IID_PPV_ARGS(&windows))))
      break;
    VARIANT location;
    ::VariantInit(&location);
    location.vt = VT_I4;
    location.lVal = CSIDL_DESKTOP;
    VARIANT root;
    ::VariantInit(&root);
    long hwnd = 0;
    if (windows->FindWindowSW(&location, &root, SWC_DESKTOP, &hwnd,
                              SWFO_NEEDDISPATCH, &desktop) != S_OK ||
        desktop == NULL)
      break;
    if (FAILED(desktop->QueryInterface(IID_PPV_ARGS(&provider))))
      break;
    if (FAILED(provider->QueryService(SID_STopLevelBrowser,
                                      IID_PPV_ARGS(&browser))))
      break;
    if (FAILED(browser->QueryActiveShellView(&view)) || view == NULL)
      break;
    if (FAILED(view->GetItemObject(SVGIO_BACKGROUND,
                                   IID_PPV_ARGS(&folder_view))) ||
        folder_view == NULL)
      break;
    VARIANT app;
    ::VariantInit(&app);
    if (FAILED(DispatchGet(folder_view, L"Application", &app)))
      break;
    if (app.vt == VT_DISPATCH && app.pdispVal != NULL) {
      shell = app.pdispVal;
      shell->AddRef();
    }
    ::VariantClear(&app);
    if (shell == NULL)
      break;
    // Shell.ShellExecute(File, Arguments, Directory, Operation, Show), by
    // name through IDispatch (no IShellDispatch2 method name, which the
    // ShellExecute macro of shellapi.h would rename).
    DISPID id = 0;
    LPOLESTR names[1] = {const_cast<LPOLESTR>(L"ShellExecute")};
    if (FAILED(shell->GetIDsOfNames(IID_NULL, names, 1, LOCALE_USER_DEFAULT,
                                    &id)))
      break;
    VARIANT args[5];  // DISPPARAMS lists the arguments last to first.
    for (VARIANT& a : args)
      ::VariantInit(&a);
    args[4].vt = VT_BSTR;
    args[4].bstrVal = ::SysAllocString(file.c_str());
    args[3].vt = VT_BSTR;
    args[3].bstrVal = ::SysAllocString(params.c_str());
    args[2].vt = VT_BSTR;
    args[2].bstrVal = ::SysAllocString(L"");
    args[1].vt = VT_BSTR;
    args[1].bstrVal = ::SysAllocString(L"open");
    args[0].vt = VT_I4;
    args[0].lVal = SW_SHOWNORMAL;
    if (args[4].bstrVal && args[3].bstrVal && args[2].bstrVal &&
        args[1].bstrVal) {
      DISPPARAMS call = {args, NULL, 5, 0};
      ok = SUCCEEDED(shell->Invoke(id, IID_NULL, LOCALE_USER_DEFAULT,
                                   DISPATCH_METHOD, &call, NULL, NULL, NULL));
    }
    for (VARIANT& a : args)
      ::VariantClear(&a);
  } while (false);
  if (shell)
    shell->Release();
  if (folder_view)
    folder_view->Release();
  if (view)
    view->Release();
  if (browser)
    browser->Release();
  if (provider)
    provider->Release();
  if (desktop)
    desktop->Release();
  if (windows)
    windows->Release();
  if (SUCCEEDED(init))
    ::CoUninitialize();
  return ok;
}

enum class Where {
  // Not elevated (or the whole desktop runs elevated): do the work here.
  kRunHere,
  // Elevated: started again un-elevated through the desktop shell. Exit.
  kHandedOff,
  // Elevated, and the shell cannot start it un-elevated for this user (no
  // shell, another account's shell, or the start failed). Exit.
  kRefused,
};

// Kaoke (L1): KaokeServer.exe and KaokeDeployer.exe work on the user's data
// folder (YAML, Lua through librime-lua, the build folder). Elevated, that
// would let Medium code of the same user (which can write that folder,
// plant junctions or hard links in it, or stop the server) have it run or
// written by a High-integrity process. So if this process is elevated
// through UAC, it starts this same exe with `params` through the desktop
// shell, i.e. un-elevated as the shell's user, and the caller exits. Only
// when the shell itself runs elevated as this user (the whole desktop is
// elevated) does the work stay here. Sandboxed and unknown levels are
// refused: the callers reject those first.
inline Where RunUnelevated(const std::wstring& params) {
  const Level level = ProcessLevel();
  if (level == Level::kNormal)
    return Where::kRunHere;
  if (level != Level::kElevated)
    return Where::kRefused;
  Level shell = Level::kUnknown;
  bool same_user = false;
  if (!DesktopShell(&shell, &same_user) || !same_user)
    return Where::kRefused;
  if (shell == Level::kElevated)
    return Where::kRunHere;
  if (shell != Level::kNormal)
    return Where::kRefused;
  std::vector<wchar_t> self(32768, L'\0');
  const DWORD n = ::GetModuleFileNameW(NULL, self.data(),
                                       static_cast<DWORD>(self.size()));
  if (n == 0 || n >= self.size())
    return Where::kRefused;
  const std::wstring exe(self.data(), n);
  if (ShellExecuteThroughShell(exe, params))
    return Where::kHandedOff;
  if (!params.empty())
    return Where::kRefused;
  // Without arguments, the same hand-off the installer uses: explorer.exe
  // passes the file to the running shell, which starts it un-elevated.
  wchar_t windir[MAX_PATH] = {0};
  const UINT len = ::GetWindowsDirectoryW(windir, MAX_PATH);
  if (len == 0 || len >= MAX_PATH)
    return Where::kRefused;
  const std::wstring explorer = std::wstring(windir) + L"\\explorer.exe";
  const std::wstring quoted = L"\"" + exe + L"\"";
  if (reinterpret_cast<INT_PTR>(::ShellExecuteW(NULL, L"open", explorer.c_str(),
                                                quoted.c_str(), NULL,
                                                SW_SHOWNORMAL)) > 32)
    return Where::kHandedOff;
  return Where::kRefused;
}

}  // namespace kaoke
