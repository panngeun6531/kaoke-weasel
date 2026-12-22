#include "stdafx.h"
#include "WeaselDeployer.h"
#include "Configurator.h"
#include "SwitcherSettingsDialog.h"
#include "UIStyleSettings.h"
#include "UIStyleSettingsDialog.h"
#include "DictManagementDialog.h"
#include "KaokeSettingsDialog.h"
#include <WeaselConstants.h>
#include <WeaselIPC.h>
#include <WeaselIPCData.h>
#include <WeaselUtility.h>
#pragma warning(disable : 4005)
#include <rime_api.h>
#include <rime_levers_api.h>
#pragma warning(default : 4005)
#include <cstring>
#include <filesystem>
#include <fstream>
#include "WeaselDeployer.h"

static void CreateFileIfNotExist(std::string filename) {
  std::filesystem::path file_path = WeaselUserDataPath() / u8tow(filename);
  DWORD dwAttrib = GetFileAttributes(file_path.c_str());
  if (!(INVALID_FILE_ATTRIBUTES != dwAttrib &&
        0 == (dwAttrib & FILE_ATTRIBUTE_DIRECTORY))) {
    std::wofstream o(file_path.c_str(), std::ios::app);
    o.close();
  }
}
Configurator::Configurator() {
  CreateFileIfNotExist("default.custom.yaml");
  CreateFileIfNotExist("weasel.custom.yaml");
}

void Configurator::Initialize() {
  RIME_STRUCT(RimeTraits, weasel_traits);
  std::string shared_dir = wtou8(WeaselSharedDataPath().wstring());
  std::string user_dir = wtou8(WeaselUserDataPath().wstring());
  weasel_traits.shared_data_dir = shared_dir.c_str();
  weasel_traits.user_data_dir = user_dir.c_str();
  weasel_traits.prebuilt_data_dir = weasel_traits.shared_data_dir;
  std::string distribution_name = wtou8(get_weasel_ime_name());
  weasel_traits.distribution_name = distribution_name.c_str();
  weasel_traits.distribution_code_name = WEASEL_CODE_NAME;
  weasel_traits.distribution_version = WEASEL_VERSION;
  weasel_traits.app_name = "rime.weasel";
  std::string log_dir = WeaselLogPath().u8string();
  weasel_traits.log_dir = log_dir.c_str();
  RimeApi* rime_api = rime_get_api();
  assert(rime_api);
  rime_api->setup(&weasel_traits);
  LOG(INFO) << "WeaselDeployer reporting.";
  rime_api->deployer_initialize(NULL);
}

static bool configure_switcher(RimeLeversApi* api,
                               RimeSwitcherSettings* switchcer_settings,
                               bool* reconfigured) {
  RimeCustomSettings* settings = (RimeCustomSettings*)switchcer_settings;
  if (!api->load_settings(settings))
    return false;
  SwitcherSettingsDialog dialog(switchcer_settings);
  if (dialog.DoModal() == IDOK) {
    if (api->save_settings(settings))
      *reconfigured = true;
    return true;
  }
  return false;
}

static bool configure_ui(RimeLeversApi* api,
                         UIStyleSettings* ui_style_settings,
                         bool* reconfigured) {
  RimeCustomSettings* settings = ui_style_settings->settings();
  if (!api->load_settings(settings))
    return false;
  UIStyleSettingsDialog dialog(ui_style_settings);
  if (dialog.DoModal() == IDOK) {
    if (api->save_settings(settings))
      *reconfigured = true;
    return true;
  }
  return false;
}

int Configurator::Run(bool installing) {
  // Kaoke: Settings (no arguments) opens the Kaoke settings window, which
  // saves and deploys by itself. Only a style saved without a deploy after
  // it (e.g. the window was cancelled) is deployed here.
  if (!installing) {
    bool reconfigured = false;
    if (!ShowKaokeSettings(&reconfigured))
      return 1;
    if (reconfigured)
      return UpdateWorkspace(reconfigured);
    return 0;
  }

  RimeModule* levers = rime_get_api()->find_module("levers");
  if (!levers)
    return 1;
  RimeLeversApi* api = (RimeLeversApi*)levers->get_api();
  if (!api)
    return 1;

  bool reconfigured = false;

  RimeSwitcherSettings* switcher_settings = api->switcher_settings_init();
  UIStyleSettings ui_style_settings;

  bool skip_switcher_settings =
      installing && !api->is_first_run((RimeCustomSettings*)switcher_settings);
  bool skip_ui_style_settings =
      installing && !api->is_first_run(ui_style_settings.settings());

  (skip_switcher_settings ||
   configure_switcher(api, switcher_settings, &reconfigured)) &&
      (skip_ui_style_settings ||
       configure_ui(api, &ui_style_settings, &reconfigured));

  api->custom_settings_destroy((RimeCustomSettings*)switcher_settings);

  if (installing || reconfigured) {
    return UpdateWorkspace(reconfigured);
  }
  return 0;
}

bool Configurator::ShowKaokeSettings(bool* style_pending) {
  KaokeSettingsDialog dialog(this);
  const INT_PTR result = dialog.DoModal();
  *style_pending = dialog.style_pending();
  return result != -1;
}

bool Configurator::ConfigureStyle() {
  RimeModule* levers = rime_get_api()->find_module("levers");
  if (!levers)
    return false;
  RimeLeversApi* api = (RimeLeversApi*)levers->get_api();
  if (!api)
    return false;
  bool reconfigured = false;
  UIStyleSettings ui_style_settings;
  configure_ui(api, &ui_style_settings, &reconfigured);
  return reconfigured;
}

Configurator::DeployerLock Configurator::WithDeployerMutex(
    int retries,
    const std::function<void()>& work) {
  HANDLE hMutex = NULL;
  for (int attempt = 0;; ++attempt) {
    hMutex = CreateMutex(NULL, TRUE, L"KaokeTypingDeployerMutex");
    if (!hMutex) {
      LOG(ERROR) << "Error creating KaokeTypingDeployerMutex.";
      return DeployerLock::kNoMutex;
    }
    if (GetLastError() != ERROR_ALREADY_EXISTS)
      break;
    CloseHandle(hMutex);
    hMutex = NULL;
    if (attempt >= retries) {
      LOG(WARNING)
          << "another deployer process is running; aborting operation.";
      return DeployerLock::kBusy;
    }
    Sleep(100);
  }

  weasel::Client client;
  if (client.Connect()) {
    LOG(INFO) << "Turning WeaselServer into maintenance mode.";
    client.StartMaintenance();
  }

  work();

  CloseHandle(hMutex);  // should be closed before resuming service.

  if (client.Connect()) {
    LOG(INFO) << "Resuming service.";
    client.EndMaintenance();
  }
  return DeployerLock::kDone;
}

int Configurator::UpdateWorkspace(bool report_errors) {
  const DeployerLock lock = WithDeployerMutex(0, [] {
    RimeApi* rime = rime_get_api();
    // initialize default config, preset schemas
    rime->deploy();
    // initialize weasel config
    rime->deploy_config_file("weasel.yaml", "config_version");
  });
  if (lock == DeployerLock::kBusy && report_errors) {
    // MessageBox(NULL,
    // L"正在執行另一項部署任務，方纔所做的修改將在輸入法再次啓動後生效。",
    // L"【Kaoke Typing】", MB_OK | MB_ICONINFORMATION);
    MSG_BY_IDS(IDS_STR_DEPLOYING_RESTARTREQ, IDS_STR_WEASEL,
               MB_OK | MB_ICONINFORMATION);
  }
  if (lock != DeployerLock::kDone) {
    return 1;
  }
  return 0;
}

// Kaoke: the deployed schema the settings window depends on opens and is
// lao_karaoke.
static bool KaokeSchemaOpens(RimeApi* rime) {
  RimeConfig config = {0};
  if (!rime->schema_open("lao_karaoke", &config)) {
    LOG(ERROR) << "lao_karaoke schema does not open after the deploy.";
    return false;
  }
  const char* id = rime->config_get_cstring(&config, "schema/schema_id");
  const bool ok = id != NULL && strcmp(id, "lao_karaoke") == 0;
  rime->config_close(&config);
  if (!ok)
    LOG(ERROR) << "deployed lao_karaoke schema has no matching schema_id.";
  return ok;
}

// Kaoke (L3): a deploy just finishing elsewhere (KaokeServer's own, or
// another deployer) gets about a second to release the mutex.
static constexpr int kDeployAndVerifyRetries = 10;

bool Configurator::DeployAndVerify() {
  bool ok = false;
  const DeployerLock lock = WithDeployerMutex(kDeployAndVerifyRetries, [&ok] {
    RimeApi* rime = rime_get_api();
    // initialize default config, preset schemas
    const Bool deployed = rime->deploy();
    // initialize weasel config
    rime->deploy_config_file("weasel.yaml", "config_version");
    if (!deployed)
      LOG(ERROR) << "deploy failed.";
    ok = deployed && KaokeSchemaOpens(rime);
  });
  return lock == DeployerLock::kDone && ok;
}

int Configurator::DictManagement() {
  HANDLE hMutex = CreateMutex(NULL, TRUE, L"KaokeTypingDeployerMutex");
  if (!hMutex) {
    LOG(ERROR) << "Error creating KaokeTypingDeployerMutex.";
    return 1;
  }
  if (GetLastError() == ERROR_ALREADY_EXISTS) {
    LOG(WARNING) << "another deployer process is running; aborting operation.";
    CloseHandle(hMutex);
    // MessageBox(NULL, L"正在執行另一項部署任務，請稍候再試。", L"【Kaoke Typing】",
    // MB_OK | MB_ICONINFORMATION);
    MSG_BY_IDS(IDS_STR_DEPLOYING_WAIT, IDS_STR_WEASEL,
               MB_OK | MB_ICONINFORMATION);
    return 1;
  }

  weasel::Client client;
  if (client.Connect()) {
    LOG(INFO) << "Turning WeaselServer into maintenance mode.";
    client.StartMaintenance();
  }

  {
    RimeApi* rime = rime_get_api();
    if (RIME_API_AVAILABLE(rime, run_task)) {
      rime->run_task("installation_update");  // setup user data sync dir
    }
    DictManagementDialog dlg;
    dlg.DoModal();
  }

  CloseHandle(hMutex);  // should be closed before resuming service.

  if (client.Connect()) {
    LOG(INFO) << "Resuming service.";
    client.EndMaintenance();
  }
  return 0;
}

int Configurator::SyncUserData() {
  HANDLE hMutex = CreateMutex(NULL, TRUE, L"KaokeTypingDeployerMutex");
  if (!hMutex) {
    LOG(ERROR) << "Error creating KaokeTypingDeployerMutex.";
    return 1;
  }
  if (GetLastError() == ERROR_ALREADY_EXISTS) {
    LOG(WARNING) << "another deployer process is running; aborting operation.";
    CloseHandle(hMutex);
    // MessageBox(NULL, L"正在執行另一項部署任務，請稍候再試。", L"【Kaoke Typing】",
    // MB_OK | MB_ICONINFORMATION);
    MSG_BY_IDS(IDS_STR_DEPLOYING_WAIT, IDS_STR_WEASEL,
               MB_OK | MB_ICONINFORMATION);
    return 1;
  }

  weasel::Client client;
  if (client.Connect()) {
    LOG(INFO) << "Turning WeaselServer into maintenance mode.";
    client.StartMaintenance();
  }

  {
    RimeApi* rime = rime_get_api();
    if (!rime->sync_user_data()) {
      LOG(ERROR) << "Error synching user data.";
      CloseHandle(hMutex);
      return 1;
    }
    rime->join_maintenance_thread();
  }

  CloseHandle(hMutex);  // should be closed before resuming service.

  if (client.Connect()) {
    LOG(INFO) << "Resuming service.";
    client.EndMaintenance();
  }
  return 0;
}
