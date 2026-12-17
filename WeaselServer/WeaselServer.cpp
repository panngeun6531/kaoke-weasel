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
#include <KaokeServerLog.h>
#include <winsparkle.h>
#include <functional>
#include <ShellScalingApi.h>
#include <WinUser.h>
#include <atomic>
#include <memory>
#include <string>
#include <thread>
#include <atlstr.h>
#pragma comment(lib, "Shcore.lib")
CAppModule _Module;

// Kaoke (FIELD-4): how long /restart waits for the running server to exit.
static constexpr ULONGLONG kRestartWaitMs = 15000;

// Kaoke (FIELD-4): one server per user and session. Takes the
// single-instance mutex (weasel::ServerInstanceMutexName) and returns its
// handle, which the process holds until it ends; NULL if this process must
// not serve.
//
// A plain start (no arguments: the HKLM Run value, start_service.bat, the
// installer) never replaces a running server: it exits. Upstream's "restart
// if already running" let every app's start_service.bat shut down the
// server, also one still initializing RIME, so after sign-in a server was
// started and killed several times a second and none ever served
// (FIELD-4). Only /restart (the language bar's "Rerun service", KaokeSetup's
// restart) asks the running server to quit and serves once it has gone,
// within kRestartWaitMs.
static HANDLE TakeServerInstance(bool restart) {
  const std::wstring name = weasel::ServerInstanceMutexName();
  // The quit request goes out on its own thread: a server reads it only
  // once its listener runs (after RIME has initialized), and one that never
  // answers must not hold this process past the deadline. It stops asking
  // as soon as this process owns the mutex, before it creates its own pipe.
  auto stop = std::make_shared<std::atomic<bool>>(false);
  bool asking = false;
  const ULONGLONG deadline = ::GetTickCount64() + kRestartWaitMs;
  for (;;) {
    HANDLE mutex = ::CreateMutexW(NULL, FALSE, name.c_str());
    const DWORD err = ::GetLastError();
    if (mutex != NULL && err != ERROR_ALREADY_EXISTS) {
      stop->store(true);
      if (asking)
        kaoke::ServerLogInfo(
            L"/restart: the previous server has exited; serving in its "
            L"place.");
      return mutex;
    }
    // Another server's mutex: never keep it alive.
    if (mutex != NULL) {
      ::CloseHandle(mutex);
    } else if (err != ERROR_ACCESS_DENIED) {
      kaoke::ServerLogWarning(
          L"cannot create the single-instance mutex (error " +
          std::to_wstring(err) + L"); not serving.");
      return NULL;
    }
    if (!restart) {
      kaoke::ServerLogInfo(
          L"another KaokeServer of this user is already running in this "
          L"session (starting or serving); this plain start exits. "
          L"/restart replaces it.");
      return NULL;
    }
    if (!asking) {
      asking = true;
      kaoke::ServerLogInfo(
          L"/restart: asking the running KaokeServer to quit.");
      try {
        std::thread([stop] {
          while (!stop->load()) {
            weasel::Client client;
            if (client.Connect() && !stop->load())
              client.ShutdownServer();
            ::Sleep(500);
          }
        }).detach();
      } catch (...) {
        kaoke::ServerLogWarning(
            L"/restart: cannot start the thread that asks the running "
            L"server to quit.");
      }
    }
    if (::GetTickCount64() >= deadline) {
      stop->store(true);
      kaoke::ServerLogWarning(
          L"/restart: the running KaokeServer did not exit within " +
          std::to_wstring(kRestartWaitMs / 1000) + L" s; not serving.");
      return NULL;
    }
    ::Sleep(100);
  }
}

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
    if (kaoke::GetProcessUserSid(sid) &&
        kaoke::IsServiceAccount(sid.data())) {
      // Only to the debugger: such a process never writes the log file.
      kaoke::ServerLogWarning(
          L"runs as LocalSystem or a service account; not serving.");
      return 1;
    }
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
    if (client.Connect()) {  // try to connect to running server
      kaoke::ServerLogInfo(L"/quit: asking the running KaokeServer to quit.");
      client.ShutdownServer();
    } else {
      kaoke::ServerLogInfo(L"/quit: no running KaokeServer to ask.");
    }
    return 0;
  }

  // Kaoke (T7): serve only at Medium integrity or higher, never in an
  // AppContainer. Medium and High clients reject a sandboxed server, and
  // one that took the single-instance mutex and the pipe would lock them
  // out for the whole session (a low-integrity app's start_service.bat
  // started it). Exit before taking either, so a Medium start can follow.
  const kaoke::Level level = kaoke::ProcessLevel();
  if (level == kaoke::Level::kSandboxed || level == kaoke::Level::kUnknown) {
    // Only to the debugger: a sandboxed process never writes the log file.
    kaoke::ServerLogWarning(
        L"sandboxed or unknown integrity level (T7); not serving.");
    return 0;
  }

  // Kaoke (L1): never serve elevated. An elevated app's start_service.bat
  // (or "Run as administrator") started this server: start it again
  // un-elevated through the desktop shell and exit, before /userdir, the
  // single-instance mutex, /restart, and any user-data work (RIME loads the
  // user's YAML and Lua). Only if the whole desktop runs elevated does it
  // serve here; with another account's shell or no shell it does not serve.
  // Only to the debugger: an elevated process never writes the log file.
  const kaoke::Where where = kaoke::RunUnelevated(lpstrCmdLine, handed_off);
  if (where == kaoke::Where::kHandedOff) {
    kaoke::ServerLogInfo(
        L"elevated; started again un-elevated through the desktop shell "
        L"(L1). This process exits.");
    return 0;
  }
  if (where != kaoke::Where::kRunHere) {
    kaoke::ServerLogWarning(
        L"elevated, and the desktop shell cannot start it un-elevated for "
        L"this user (L1); not serving.");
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

  // Kaoke (FIELD-4): one server per user and session, decided before any
  // heavy work (RIME, the pipe, the UI). A plain start exits if a server
  // already runs; only /restart replaces it (TakeServerInstance). The
  // handle is never closed: the mutex lives exactly as long as this process.
  const bool restart = !wcscmp(L"/restart", lpstrCmdLine);
  if (TakeServerInstance(restart) == NULL)
    return 0;
  {
    const std::string version(WEASEL_VERSION);  // ASCII digits and dots
    kaoke::ServerLogInfo(std::wstring(L"starting") +
                         (restart ? L" (/restart)" : L"") + L", version " +
                         std::wstring(version.begin(), version.end()) + L".");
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
    kaoke::ServerLogWarning(L"an exception ended the server.");
    nRet = -1;
  }
  kaoke::ServerLogInfo(L"exiting (code " + std::to_wstring(nRet) + L").");

  _Module.Term();
  ::CoUninitialize();

  return nRet;
}
