// WeaselServer.cpp : main source file for KaokeServer.exe
//
//	WTL MessageLoop 封装了消息循环. 实现了 getmessage/dispatchmessage....

#include "stdafx.h"
#include "resource.h"
#include "WeaselService.h"
#include <WeaselIPC.h>
#include <WeaselUI.h>
#include <RimeWithWeasel.h>
#include <WeaselUtility.h>
#include <KaokeUser.h>
#include <KaokeElevation.h>
#include <winsparkle.h>
#include <functional>
#include <ShellScalingApi.h>
#include <WinUser.h>
#include <memory>
#include <atlstr.h>
#pragma comment(lib, "Shcore.lib")
CAppModule _Module;

int WINAPI _tWinMain(HINSTANCE hInstance,
                     HINSTANCE /*hPrevInstance*/,
                     LPTSTR lpstrCmdLine,
                     int nCmdShow) {
  // Kaoke (m3): before anything reads the arguments.
  const bool handed_off = kaoke::TakeHandOffMarker(lpstrCmdLine);

  LANGID langId = get_language_id();
  SetThreadUILanguage(langId);
  SetThreadLocale(langId);

  if (!IsWindowsBlueOrLaterEx()) {
    CString info, cap;
    info.LoadStringW(IDS_STR_SYSTEM_VERSION_WARNING);
    cap.LoadStringW(IDS_STR_SYSTEM_VERSION_WARNING_CAPTION);
    MessageBoxExW(NULL, info, cap, MB_ICONERROR, langId);
    return 0;
  }
  SetProcessDpiAwareness(PROCESS_PER_MONITOR_DPI_AWARE);

  // 防止服务进程开启输入法
  ImmDisableIME(-1);

  // Never run as LocalSystem or a service account (e.g. started by an
  // installer running as SYSTEM): there is no user to type for. Checked by
  // SID; upstream compared the (localised) user name with "SYSTEM".
  {
    std::vector<BYTE> sid;
    if (kaoke::GetProcessUserSid(sid) && kaoke::IsServiceAccount(sid.data()))
      return 1;
  }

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

  if (!wcscmp(L"/ascii", lpstrCmdLine) || !wcscmp(L"/nascii", lpstrCmdLine)) {
    weasel::Client client;
    bool ascii = !wcscmp(L"/ascii", lpstrCmdLine);
    if (client.Connect())  // try to connect to running server
    {
      if (ascii)
        client.TrayCommand(ID_WEASELTRAY_ENABLE_ASCII);
      else
        client.TrayCommand(ID_WEASELTRAY_DISABLE_ASCII);
    }
    return 0;
  }

  // command line option /q stops the running server
  bool quit = !wcscmp(L"/q", lpstrCmdLine) || !wcscmp(L"/quit", lpstrCmdLine);
  if (quit) {
    weasel::Client client;
    if (client.Connect())  // try to connect to running server
      client.ShutdownServer();
    return 0;
  }

  // Kaoke (T7): serve only at Medium integrity or higher, never in an
  // AppContainer. Medium and High clients reject a sandboxed server, and
  // one that took the single-instance mutex and the pipe would lock them
  // out for the whole session (a low-integrity app's start_service.bat
  // started it). Exit before taking either, so a Medium start can follow.
  const kaoke::Level level = kaoke::ProcessLevel();
  if (level == kaoke::Level::kSandboxed || level == kaoke::Level::kUnknown) {
    OutputDebugStringW(
        L"KaokeServer: sandboxed or unknown integrity level; not serving.\n");
    return 0;
  }

  // Kaoke (L1): never serve elevated. An elevated app's start_service.bat
  // (or "Run as administrator") started this server: start it again
  // un-elevated through the desktop shell and exit, before /userdir, the
  // restart of a running server, and any user-data work (RIME loads the
  // user's YAML and Lua). Only if the whole desktop runs elevated does it
  // serve here; with another account's shell or no shell it does not serve.
  if (kaoke::RunUnelevated(lpstrCmdLine, handed_off) !=
      kaoke::Where::kRunHere) {
    OutputDebugStringW(
        L"KaokeServer: elevated; handed to the desktop shell or not "
        L"serving.\n");
    return 0;
  }

  if (!wcscmp(L"/userdir", lpstrCmdLine)) {
    CreateDirectory(WeaselUserDataPath().c_str(), NULL);
    WeaselServerApp::explore(WeaselUserDataPath());
    return 0;
  }
  if (!wcscmp(L"/weaseldir", lpstrCmdLine)) {
    WeaselServerApp::explore(WeaselServerApp::install_dir());
    return 0;
  }

  // restart if already running
  {
    weasel::Client client;
    if (client.Connect())  // try to connect to running server
    {
      client.ShutdownServer();
      int retry = 0;
      while (client.Connect() && retry < 10) {
        client.ShutdownServer();
        retry++;
        Sleep(50);
      }
      if (retry >= 10)
        return 0;
    }
  }

  bool check_updates = !wcscmp(L"/update", lpstrCmdLine);
  if (check_updates) {
    WeaselServerApp::check_update();
  }

  CreateDirectory(WeaselUserDataPath().c_str(), NULL);

  int nRet = 0;
  try {
    WeaselServerApp app;
    RegisterApplicationRestart(NULL, 0);
    nRet = app.Run();
  } catch (...) {
    // bad luck...
    nRet = -1;
  }

  _Module.Term();
  ::CoUninitialize();

  return nRet;
}
