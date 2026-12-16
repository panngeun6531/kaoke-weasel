#pragma once

#include "resource.h"
#include <resource.h>
#include <WeaselIPC.h>
#include <WeaselUI.h>
#include <RimeWithWeasel.h>
#include <WeaselUtility.h>
#include <filesystem>
#include <functional>
#include <memory>
#include <winsparkle.h>

#include "WeaselTrayIcon.h"

namespace fs = std::filesystem;

class WeaselServerApp {
 public:
  static bool execute(const fs::path& cmd, const std::wstring& args) {
    return (uintptr_t)ShellExecuteW(NULL, NULL, cmd.c_str(), args.c_str(), NULL,
                                    SW_SHOWNORMAL) > 32;
  }

  static bool explore(const fs::path& path) {
    std::wstring quoted_path(L"\"" + path.wstring() + L"\"");
    return (uintptr_t)ShellExecuteW(NULL, L"explore", quoted_path.c_str(), NULL,
                                    NULL, SW_SHOWNORMAL) > 32;
  }

  static bool open(const fs::path& path) {
    return (uintptr_t)ShellExecuteW(NULL, L"open", path.c_str(), NULL, NULL,
                                    SW_SHOWNORMAL) > 32;
  }

  // Kaoke (L5): WinSparkle is used only when the EdDSAPub resource holds a
  // real key. Dev and CI builds carry the placeholder (a release refuses it,
  // tools/check_winsparkle.py --release): WinSparkle 0.9.4 would still
  // download the feed's installer and only then fail the signature check
  // with an error window, and with no key at all it would accept unsigned
  // updates. So with the placeholder or no key there is no update check.
  static bool updates_enabled() {
    const std::string key = GetCustomResource("EdDSAPub", "EDDSA");
    return !key.empty() && key != "KAOKE_EDDSA_PUBLIC_KEY_PLACEHOLDER";
  }

  static bool check_update() {
    if (!updates_enabled()) {
      ::OutputDebugStringW(
          L"KaokeServer: no update signing key in this build; update checks "
          L"are off.\n");
      return false;
    }
    // when checked manually, show testing versions too
    std::string feed_url = GetCustomResource("ManualUpdateFeedURL", "APPCAST");
    std::wstring channel{};
    auto ret = RegGetStringValue(HKEY_CURRENT_USER, WEASEL_REG_KEY,
                                 L"UpdateChannel", channel);
    if (!ret && channel == L"testing") {
      feed_url = GetCustomResource("TestingManualUpdateFeedURL", "APPCAST");
    }
    if (!feed_url.empty()) {
      win_sparkle_set_appcast_url(feed_url.c_str());
    }
    win_sparkle_check_update_with_ui();
    return true;
  }

  static fs::path install_dir() {
    WCHAR exe_path[MAX_PATH] = {0};
    GetModuleFileNameW(GetModuleHandle(NULL), exe_path, _countof(exe_path));
    return fs::path(exe_path).remove_filename();
  }

 public:
  WeaselServerApp();
  ~WeaselServerApp();
  int Run();

 protected:
  void SetupMenuHandlers();

  weasel::Server m_server;
  weasel::UI m_ui;
  WeaselTrayIcon tray_icon;
  std::unique_ptr<RimeWithWeaselHandler> m_handler;
};
