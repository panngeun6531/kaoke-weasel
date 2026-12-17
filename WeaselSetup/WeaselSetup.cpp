// WeaselSetup.cpp : main source file for KaokeSetup.exe
//

#include "stdafx.h"

#include "resource.h"
#include "WeaselUtility.h"
#include <KaokeUser.h>
#include <thread>

#include "InstallOptionsDlg.h"

#include <ShellScalingApi.h>
#pragma comment(lib, "Shcore.lib")
CAppModule _Module;

static int Run(LPTSTR lpCmdLine);
static bool IsProcAdmin();
static int RestartAsAdmin(LPTSTR lpCmdLine);

int WINAPI _tWinMain(HINSTANCE hInstance,
                     HINSTANCE /*hPrevInstance*/,
                     LPTSTR lpstrCmdLine,
                     int /*nCmdShow*/) {
  HRESULT hRes = ::CoInitialize(NULL);
  ATLASSERT(SUCCEEDED(hRes));

  AtlInitCommonControls(
      ICC_BAR_CLASSES);  // add flags to support other controls

  hRes = _Module.Init(NULL, hInstance);
  ATLASSERT(SUCCEEDED(hRes));

  LANGID langId = get_language_id();
  SetThreadUILanguage(langId);
  SetThreadLocale(langId);

  int nRet = Run(lpstrCmdLine);

  _Module.Term();
  ::CoUninitialize();

  return nRet;
}
int install(bool silent);
int uninstall(bool silent);
bool has_installed();

// Starts `exe` (no arguments) un-elevated as the user at the desktop:
// explorer.exe hands the file to the running shell, which starts it with the
// shell's own token (the desktop user, medium integrity), also when this
// process is elevated as another admin (over-the-shoulder UAC). (I2)
static void start_as_desktop_user(const std::wstring& exe) {
  WCHAR windir[MAX_PATH] = {0};
  if (GetWindowsDirectoryW(windir, _countof(windir)) == 0)
    return;
  std::wstring explorer = std::wstring(windir) + L"\\explorer.exe";
  std::wstring args = L"\"" + exe + L"\"";
  ShellExecuteW(NULL, L"open", explorer.c_str(), args.c_str(), NULL,
                SW_SHOWNORMAL);
}

static std::wstring install_dir() {
  WCHAR exe_path[MAX_PATH] = {0};
  GetModuleFileNameW(GetModuleHandle(NULL), exe_path, _countof(exe_path));
  std::wstring dir(exe_path);
  size_t pos = dir.find_last_of(L"\\");
  dir.resize(pos);
  return dir;
}

static int CustomInstall(bool installing) {
  bool silent = false;
  std::wstring user_dir;

  const WCHAR KEY[] = WEASEL_REG_KEY;
  LSTATUS ret = ERROR_SUCCESS;
  {
    // Kaoke (L1): RegGetValue with RRF_RT_REG_SZ always NUL-terminates; a
    // value of MAX_PATH characters without NUL fails instead of being read
    // past the end of `value`.
    WCHAR value[MAX_PATH] = {0};
    DWORD len = sizeof(value);
    ret = RegGetValueW(HKEY_CURRENT_USER, KEY, L"RimeUserDir", RRF_RT_REG_SZ,
                       NULL, value, &len);
    if (ret == ERROR_SUCCESS) {
      user_dir = value;
      // The options were chosen before (this function always writes
      // RimeUserDir; upstream used its "Hant" value as this marker):
      // reinstall with them, without the dialog.
      if (installing)
        silent = true;
    }
  }
  bool _has_installed = has_installed();
  if (!silent) {
    InstallOptionsDialog dlg;
    dlg.installed = _has_installed;
    dlg.user_dir = user_dir;
    if (IDOK != dlg.DoModal()) {
      if (!installing)
        return 1;  // aborted by user
    } else {
      user_dir = dlg.user_dir;
      _has_installed = dlg.installed;
    }
  }
  if (!_has_installed)
    if (0 != install(silent))
      return 1;

  if (user_dir.empty()) {
    // default user dir %AppData%\KaokeTyping
    WCHAR _path[MAX_PATH] = {0};
    ExpandEnvironmentStringsW(WEASEL_DEFAULT_USER_DIR, _path, _countof(_path));
    user_dir = std::wstring(_path);
  }
  ret = SetRegKeyValue(HKEY_CURRENT_USER, KEY, L"RimeUserDir", user_dir.c_str(),
                       REG_SZ, false);
  if (FAILED(HRESULT_FROM_WIN32(ret))) {
    MSG_BY_IDS(IDS_STR_ERR_WRITE_USER_DIR, IDS_STR_INSTALL_FAILED,
               MB_ICONERROR | MB_OK);
    return 1;
  }
  if (_has_installed) {
    std::wstring dir(install_dir());
    const kaoke::Account account = kaoke::ProcessAccount();
    std::thread th([dir, account]() {
      // Kaoke (FIELD-4): a plain start leaves a running server alone, so
      // the restart is asked for with /restart. As the desktop user (also
      // elevated: KaokeServer.exe then starts itself again, with /restart,
      // un-elevated through the desktop shell, L1) it replaces the user's
      // running server, which then reads the new RimeUserDir. As another
      // account (over-the-shoulder UAC) the RimeUserDir just written is that
      // account's, not the desktop user's, so the desktop user's server only
      // needs to be running: a plain start through explorer.exe (I2), which
      // exits if one already is. Nothing to start without a desktop user
      // (SYSTEM, session 0).
      if (account == kaoke::Account::kDesktopUser)
        ShellExecuteW(NULL, L"open", (dir + L"\\KaokeServer.exe").c_str(),
                      L"/restart", dir.c_str(), SW_SHOWNORMAL);
      else if (account != kaoke::Account::kNoDesktopUser)
        start_as_desktop_user(dir + L"\\KaokeServer.exe");
      // Deploy only into this account's own user folder. Otherwise the
      // restarted server's maintenance deploys the user's folder itself.
      if (account == kaoke::Account::kDesktopUser) {
        Sleep(1000);
        ShellExecuteW(NULL, NULL, (dir + L"\\KaokeDeployer.exe").c_str(),
                      L"/deploy", NULL, SW_SHOWNORMAL);
      }
    });
    th.detach();
    MSG_BY_IDS(IDS_STR_MODIFY_SUCCESS_INFO, IDS_STR_MODIFY_SUCCESS_CAP,
               MB_ICONINFORMATION | MB_OK);
  }

  return 0;
}

LPCTSTR GetParamByPrefix(LPCTSTR lpCmdLine, LPCTSTR prefix) {
  return (wcsncmp(lpCmdLine, prefix, wcslen(prefix)) == 0)
             ? (lpCmdLine + wcslen(prefix))
             : 0;
}

static int Run(LPTSTR lpCmdLine) {
  constexpr bool silent = true;
  // parameter /? or /help to show commandline args
  if (!wcscmp(L"/?", lpCmdLine) || !wcscmp(L"/help", lpCmdLine)) {
    WCHAR msg[1024] = {0};
    if (LoadString(GetModuleHandle(NULL), IDS_STR_HELP, msg,
                   sizeof(msg) / sizeof(TCHAR))) {
      MessageBox(NULL, msg, L"KaokeSetup", MB_ICONINFORMATION | MB_OK);
    } else {
      MessageBox(
          NULL,
          L"Usage: KaokeSetup.exe [options]\n"
          L"/? or /help    - Show this help message\n"
          L"/u             - Uninstall Kaoke Typing\n"
          L"/i             - Install Kaoke Typing\n"
          L"/s             - Install Kaoke Typing silently\n"
          L"/ls            - Set Kaoke Typing language to Simplified Chinese\n"
          L"/lt            - Set Kaoke Typing language to Traditional Chinese\n"
          L"/le            - Set Kaoke Typing language to English\n"
          L"/eu            - Enable automatic update check\n"
          L"/du            - Disable automatic update check\n"
          L"/toggleime     - Toggle IME on open/close(ctrl+space)\n"
          L"/toggleascii   - Toggle ASCII on open/close(ctrl+space)\n"
          L"/testing       - Set update channel to testing\n"
          L"/release       - Set update channel to release\n"
          L"/userdir:<dir> - Set user directory\n",
          L"KaokeSetup", MB_ICONINFORMATION | MB_OK);
    }
    return 0;
  }
  // For the installer: which account runs this (installer/kaoke.nsi). Exit
  // code 0: the desktop user (elevated or not); 1: another account in the
  // desktop user's session (over-the-shoulder UAC) or cannot tell; 2: no
  // desktop user (SYSTEM, a service account, session 0). No elevation.
  if (!wcscmp(L"/account", lpCmdLine)) {
    return static_cast<int>(kaoke::ProcessAccount());
  }

  bool uninstalling = !wcscmp(L"/u", lpCmdLine);
  if (uninstalling) {
    if (IsProcAdmin())
      return uninstall(silent);
    else
      return RestartAsAdmin(lpCmdLine);
  }

  if (auto res = GetParamByPrefix(lpCmdLine, L"/userdir:")) {
    return SetRegKeyValue(HKEY_CURRENT_USER, WEASEL_REG_KEY,
                          L"RimeUserDir", res, REG_SZ);
  }

  if (!wcscmp(L"/ls", lpCmdLine)) {
    return SetRegKeyValue(HKEY_CURRENT_USER, WEASEL_REG_KEY,
                          L"Language", L"chs", REG_SZ);
  } else if (!wcscmp(L"/lt", lpCmdLine)) {
    return SetRegKeyValue(HKEY_CURRENT_USER, WEASEL_REG_KEY,
                          L"Language", L"cht", REG_SZ);
  } else if (!wcscmp(L"/le", lpCmdLine)) {
    return SetRegKeyValue(HKEY_CURRENT_USER, WEASEL_REG_KEY,
                          L"Language", L"eng", REG_SZ);
  }

  if (!wcscmp(L"/eu", lpCmdLine)) {
    return SetRegKeyValue(HKEY_CURRENT_USER, WEASEL_REG_KEY L"\\Updates",
                          L"CheckForUpdates", L"1", REG_SZ);
  }
  if (!wcscmp(L"/du", lpCmdLine)) {
    return SetRegKeyValue(HKEY_CURRENT_USER, WEASEL_REG_KEY L"\\Updates",
                          L"CheckForUpdates", L"0", REG_SZ);
  }

  if (!wcscmp(L"/toggleime", lpCmdLine)) {
    return SetRegKeyValue(HKEY_CURRENT_USER, WEASEL_REG_KEY,
                          L"ToggleImeOnOpenClose", L"yes", REG_SZ);
  }
  if (!wcscmp(L"/toggleascii", lpCmdLine)) {
    return SetRegKeyValue(HKEY_CURRENT_USER, WEASEL_REG_KEY,
                          L"ToggleImeOnOpenClose", L"no", REG_SZ);
  }
  if (!wcscmp(L"/testing", lpCmdLine)) {
    return SetRegKeyValue(HKEY_CURRENT_USER, WEASEL_REG_KEY,
                          L"UpdateChannel", L"testing", REG_SZ);
  }
  if (!wcscmp(L"/release", lpCmdLine)) {
    return SetRegKeyValue(HKEY_CURRENT_USER, WEASEL_REG_KEY,
                          L"UpdateChannel", L"release", REG_SZ);
  }

  if (!IsProcAdmin()) {
    return RestartAsAdmin(lpCmdLine);
  }

  // Silent install: always the single Lao (0x0454) TSF profile.
  if (!wcscmp(L"/s", lpCmdLine))
    return install(silent);
  bool installing = !wcscmp(L"/i", lpCmdLine);
  return CustomInstall(installing);
}

// https://learn.microsoft.com/zh-cn/windows/win32/api/securitybaseapi/nf-securitybaseapi-checktokenmembership
bool IsProcAdmin() {
  BOOL b = FALSE;
  SID_IDENTIFIER_AUTHORITY NtAuthority = SECURITY_NT_AUTHORITY;
  PSID AdministratorsGroup;
  b = AllocateAndInitializeSid(&NtAuthority, 2, SECURITY_BUILTIN_DOMAIN_RID,
                               DOMAIN_ALIAS_RID_ADMINS, 0, 0, 0, 0, 0, 0,
                               &AdministratorsGroup);

  if (b) {
    if (!CheckTokenMembership(NULL, AdministratorsGroup, &b)) {
      b = FALSE;
    }
    FreeSid(AdministratorsGroup);
  }

  return (b);
}

int RestartAsAdmin(LPTSTR lpCmdLine) {
  SHELLEXECUTEINFO execInfo{0};
  TCHAR path[MAX_PATH];
  GetModuleFileName(GetModuleHandle(NULL), path, _countof(path));
  execInfo.lpFile = path;
  execInfo.lpParameters = lpCmdLine;
  execInfo.lpVerb = _T("runas");
  execInfo.cbSize = sizeof(execInfo);
  execInfo.nShow = SW_SHOWNORMAL;
  execInfo.fMask = SEE_MASK_NOASYNC | SEE_MASK_NOCLOSEPROCESS;
  execInfo.hwnd = NULL;
  execInfo.hProcess = NULL;
  if (::ShellExecuteEx(&execInfo) && execInfo.hProcess != NULL) {
    ::WaitForSingleObject(execInfo.hProcess, INFINITE);
    DWORD dwExitCode = 0;
    ::GetExitCodeProcess(execInfo.hProcess, &dwExitCode);
    ::CloseHandle(execInfo.hProcess);
    return dwExitCode;
  }
  return -1;
}
