#include "stdafx.h"
#include "WeaselServerApp.h"
#include <KaokeUser.h>
#include <KaokeServerLog.h>
#include <filesystem>
#include <thread>

WeaselServerApp::WeaselServerApp()
    : m_handler(std::make_unique<RimeWithWeaselHandler>(&m_ui)),
      tray_icon(m_ui) {
  // m_handler.reset(new RimeWithWeaselHandler(&m_ui));
  m_server.SetRequestHandler(m_handler.get());
  SetupMenuHandlers();
}

WeaselServerApp::~WeaselServerApp() {}

int WeaselServerApp::Run() {
  if (!m_server.Start()) {
    // Kaoke (FIELD-4): the reason (pipe name held by another process, a
    // foreign DACL, ...) is the line before.
    kaoke::ServerLogWarning(
        L"cannot serve: the IPC pipe could not be created or joined; "
        L"exiting.");
    return -1;
  }

  // Per-user registration (I1): add Kaoke Typing to this user's Windows
  // language list, once per installation (include/KaokeUser.h). The installer
  // does only machine-wide work. Only when this server runs as the user at
  // the desktop: a server started as another account (e.g. an admin's, if
  // the installer's explorer.exe hand-off under over-the-shoulder UAC ended
  // up as the admin) must not change that account's list (N3). It still
  // serves. On a worker thread with its own COM apartment, so clients that
  // connect while the server starts do not wait on InstallLayoutOrTip; the
  // pipe's first instance already exists (Start) and the listener starts in
  // m_server.Run() below. If the process ends first, the marker is not
  // written and the next start tries again.
  if (kaoke::ProcessAccount() == kaoke::Account::kDesktopUser) {
    std::thread([] {
      HRESULT hr = ::CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
      kaoke::RegisterLanguageListOnce();
      if (SUCCEEDED(hr))
        ::CoUninitialize();
    }).detach();
  }

  // win_sparkle_set_appcast_url("http://localhost:8000/weasel/update/appcast.xml");
  // Kaoke (L5): no WinSparkle at all without a real signing key
  // (updates_enabled() in WeaselServerApp.h).
  const bool updates = updates_enabled();
  if (!updates)
    ::OutputDebugStringW(
        L"KaokeServer: EdDSAPub is the placeholder; WinSparkle not "
        L"initialized.\n");
  if (updates) {
    win_sparkle_set_registry_path(WEASEL_REG_KEY_A "\\Updates");
    // Automatic update checks are off until the user turns them on (no
    // WinSparkle "check automatically?" prompt either). An existing choice, e.g.
    // from KaokeSetup.exe /eu or /du, is kept.
    if (RegGetValueW(HKEY_CURRENT_USER, WEASEL_REG_KEY L"\\Updates",
                     L"CheckForUpdates", RRF_RT_ANY, NULL, NULL,
                     NULL) != ERROR_SUCCESS)
      win_sparkle_set_automatic_check_for_updates(0);
    if (GetThreadUILanguage() ==
        MAKELANGID(LANG_CHINESE, SUBLANG_CHINESE_TRADITIONAL))
      win_sparkle_set_lang("zh-TW");
    else if (GetThreadUILanguage() ==
             MAKELANGID(LANG_CHINESE, SUBLANG_CHINESE_SIMPLIFIED))
      win_sparkle_set_lang("zh-CN");
    else
      win_sparkle_set_lang("en");
    win_sparkle_init();
  }
  m_ui.Create(m_server.GetHWnd());

  m_handler->Initialize();
  m_handler->OnUpdateUI([this]() { tray_icon.Refresh(); });

  tray_icon.Create(m_server.GetHWnd());
  tray_icon.Refresh();

  kaoke::ServerLogInfo(L"RIME initialized; serving.");
  int ret = m_server.Run();
  kaoke::ServerLogInfo(L"stopped serving (code " + std::to_wstring(ret) +
                       L"); finalizing RIME.");

  m_handler->Finalize();
  m_ui.Destroy();
  tray_icon.RemoveIcon();
  if (updates)
    win_sparkle_cleanup();

  return ret;
}

void WeaselServerApp::SetupMenuHandlers() {
  std::filesystem::path dir = install_dir();
  m_server.AddMenuHandler(ID_WEASELTRAY_QUIT, [this] {
    kaoke::ServerLogInfo(L"Quit chosen in the tray or language-bar menu.");
    return m_server.Stop() == 0;
  });
  m_server.AddMenuHandler(ID_WEASELTRAY_DEPLOY,
                          std::bind(execute, dir / L"KaokeDeployer.exe",
                                    std::wstring(L"/deploy")));
  m_server.AddMenuHandler(
      ID_WEASELTRAY_SETTINGS,
      std::bind(execute, dir / L"KaokeDeployer.exe", std::wstring()));
  m_server.AddMenuHandler(
      ID_WEASELTRAY_DICT_MANAGEMENT,
      std::bind(execute, dir / L"KaokeDeployer.exe", std::wstring(L"/dict")));
  m_server.AddMenuHandler(
      ID_WEASELTRAY_SYNC,
      std::bind(execute, dir / L"KaokeDeployer.exe", std::wstring(L"/sync")));
  m_server.AddMenuHandler(ID_WEASELTRAY_WIKI,
                          std::bind(open, L"https://rime.im/docs/"));
  m_server.AddMenuHandler(ID_WEASELTRAY_HOMEPAGE,
                          std::bind(open, L"https://rime.im/"));
  m_server.AddMenuHandler(ID_WEASELTRAY_FORUM,
                          std::bind(open, L"https://rime.im/discuss/"));
  m_server.AddMenuHandler(ID_WEASELTRAY_CHECKUPDATE, check_update);
  m_server.AddMenuHandler(ID_WEASELTRAY_INSTALLDIR, std::bind(explore, dir));
  m_server.AddMenuHandler(ID_WEASELTRAY_USERCONFIG,
                          std::bind(explore, WeaselUserDataPath()));
  m_server.AddMenuHandler(ID_WEASELTRAY_LOGDIR,
                          std::bind(explore, WeaselLogPath()));
}
