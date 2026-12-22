// WeaselDeployer.cpp : Defines the entry point for the application.
//
#include "stdafx.h"
#include <WeaselUtility.h>
#include <KaokeElevation.h>
#include <fstream>
#include "WeaselDeployer.h"
#include "Configurator.h"
#include "KaokeCli.h"
#include "kaoke/KaokeSettingsModel.h"

CAppModule _Module;

static int Run(LPTSTR lpCmdLine);
static bool ShowOpenSettingsWindow(LPCTSTR lpCmdLine);

// Kaoke (m6): exit code of an elevated start that handed the work to an
// un-elevated KaokeDeployer.exe through the desktop shell (L1). Run()
// returns only 0 (done) or 1 (failed, or another deployer is running), or
// for the /kaoke-* settings actions also 3 (refused) or 4 (bad input).
static constexpr int kExitHandedOff = 2;

int APIENTRY _tWinMain(HINSTANCE hInstance,
                       HINSTANCE hPrevInstance,
                       LPTSTR lpCmdLine,
                       int nCmdShow) {
  UNREFERENCED_PARAMETER(hPrevInstance);
  // Kaoke (m3): before anything reads the arguments.
  const bool handed_off = kaoke::TakeHandOffMarker(lpCmdLine);

  LANGID langId = get_language_id();
  SetThreadUILanguage(langId);
  SetThreadLocale(langId);

  HRESULT hRes = ::CoInitialize(NULL);
  // If you are running on NT 4.0 or higher you can use the following call
  // instead to make the EXE free threaded. This means that calls come in on a
  // random RPC thread.
  // HRESULT hRes = ::CoInitializeEx(NULL, COINIT_MULTITHREADED);
  ATLASSERT(SUCCEEDED(hRes));

  // this resolves ATL window thunking problem when Microsoft Layer for Unicode
  // (MSLU) is used
  ::DefWindowProc(NULL, 0, 0, 0L);

  AtlInitCommonControls(
      ICC_BAR_CLASSES);  // add flags to support other controls

  hRes = _Module.Init(NULL, hInstance);
  ATLASSERT(SUCCEEDED(hRes));

  // Kaoke (L1): the deployer writes into the user's data folder (and its
  // build folder), which Medium code of the same user controls: it could
  // put a junction, a mount point or a hard link there and have an elevated
  // deployer write wherever it points. Never do that elevated: an elevated
  // start (the installer's or KaokeSetup's /deploy) starts this exe again
  // with the same arguments, un-elevated, through the desktop shell, and
  // exits. If that is not possible, it does nothing (exit code 1).
  // Kaoke (m6): after a hand-off the work runs in the new process, later
  // and with a result nobody here can see, so the exit code says that
  // (kExitHandedOff), not "deployed" (0). The installer logs it as such.
  switch (kaoke::RunUnelevated(lpCmdLine, handed_off)) {
    case kaoke::Where::kRunHere:
      break;
    case kaoke::Where::kHandedOff:
      _Module.Term();
      ::CoUninitialize();
      return kExitHandedOff;
    default:
      OutputDebugStringW(
          L"KaokeDeployer: elevated and cannot start un-elevated; not "
          L"touching the user folder.\n");
      _Module.Term();
      ::CoUninitialize();
      return 1;
  }

  CreateDirectory(WeaselUserDataPath().c_str(), NULL);

  int ret = 0;
  HANDLE hMutex = CreateMutex(NULL, TRUE, L"KaokeTypingDeployerExclusiveMutex");
  if (!hMutex) {
    ret = 1;
  } else if (GetLastError() == ERROR_ALREADY_EXISTS) {
    // Kaoke (R7): Settings again while the settings window is open brings
    // that window to the front instead of opening a second one.
    ret = ShowOpenSettingsWindow(lpCmdLine) ? 0 : 1;
  } else {
    ret = Run(lpCmdLine);
  }

  if (hMutex) {
    CloseHandle(hMutex);
  }
  _Module.Term();
  ::CoUninitialize();

  return ret;
}

// Kaoke (R7, I1): true if `window` is a dialog (class #32770) of a
// KaokeDeployer.exe process, so a window of another program with the same
// title is never brought to the front.
static bool IsKaokeSettingsWindow(HWND window) {
  wchar_t name[16] = {0};
  if (::GetClassNameW(window, name, 16) == 0 || wcscmp(name, L"#32770") != 0)
    return false;
  DWORD pid = 0;
  ::GetWindowThreadProcessId(window, &pid);
  if (pid == 0)
    return false;
  HANDLE process = ::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
  if (process == NULL)
    return false;
  wchar_t image[MAX_PATH + 1] = {0};
  DWORD size = MAX_PATH;
  const BOOL ok = ::QueryFullProcessImageNameW(process, 0, image, &size);
  ::CloseHandle(process);
  if (!ok || size == 0)
    return false;
  const wchar_t* file = wcsrchr(image, L'\\');
  file = file != NULL ? file + 1 : image;
  return _wcsicmp(file, L"KaokeDeployer.exe") == 0;
}

// Kaoke (R7): for Settings (no arguments) while another KaokeDeployer.exe
// holds the exclusive mutex: if that one shows the settings window, restore
// it and bring it (or the dialog it has open) to the front. False if the
// arguments are not empty or there is no such window.
static bool ShowOpenSettingsWindow(LPCTSTR lpCmdLine) {
  if (lpCmdLine == NULL)
    return false;
  while (*lpCmdLine == L' ' || *lpCmdLine == L'\t')
    ++lpCmdLine;
  if (*lpCmdLine != L'\0')
    return false;
  HWND window = NULL;
  while ((window = ::FindWindowExW(NULL, window, NULL,
                                   kaoke::settings::kSettingsTitle)) != NULL) {
    if (!IsKaokeSettingsWindow(window))
      continue;
    ::ShowWindowAsync(window, SW_RESTORE);
    HWND front = ::GetLastActivePopup(window);
    ::SetForegroundWindow(front != NULL ? front : window);
    return true;
  }
  return false;
}

static int Run(LPTSTR lpCmdLine) {
  Configurator configurator;

  // Kaoke: the settings actions (/kaoke-*), before the other options. They
  // start librime only when they deploy (KaokeCli.h).
  if (IsKaokeCli(lpCmdLine)) {
    return RunKaokeCli(configurator);
  }

  configurator.Initialize();

  if (!wcscmp(L"/?", lpCmdLine) || !wcscmp(L"/help", lpCmdLine)) {
    WCHAR msg[1024] = {0};
    if (LoadString(GetModuleHandle(NULL), IDS_STR_HELP, msg,
                   sizeof(msg) / sizeof(TCHAR))) {
      MessageBox(NULL, msg, L"Kaoke Typing Deployer", MB_ICONINFORMATION | MB_OK);
    } else {
      MessageBox(NULL,
                 L"Usage: KaokeDeployer.exe [options]\n"
                 L"/? or /help		- Show this help message\n"
                 L"/deploy		- Update Workspace\n"
                 L"/dict		- Manage dictionary\n"
                 L"/sync		- Sync user data\n"
                 L"/install		- Install Kaoke Typing (Initial deployment)",
                 L"Kaoke Typing Deployer", MB_ICONINFORMATION | MB_OK);
    }
    return 0;
  }

  bool deployment_scheduled = !wcscmp(L"/deploy", lpCmdLine);
  if (deployment_scheduled) {
    return configurator.UpdateWorkspace();
  }

  bool dict_management = !wcscmp(L"/dict", lpCmdLine);
  if (dict_management) {
    return configurator.DictManagement();
  }

  bool sync_user_dict = !wcscmp(L"/sync", lpCmdLine);
  if (sync_user_dict) {
    return configurator.SyncUserData();
  }

  bool installing = !wcscmp(L"/install", lpCmdLine);
  return configurator.Run(installing);
}
