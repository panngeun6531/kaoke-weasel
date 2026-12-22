#pragma once

#include <functional>

class UIStyleSettings;

class Configurator {
 public:
  explicit Configurator();

  void Initialize();
  // installing == false (tray Settings): the Kaoke settings window.
  // installing == true (/install): the first-run dialogs, as before.
  int Run(bool installing);
  // Kaoke: the style dialog (UIStyleSettingsDialog), for the settings
  // window's Style button. True when the style was saved through levers;
  // the change takes effect at the next deploy.
  bool ConfigureStyle();
  int UpdateWorkspace(bool report_errors = false);
  // Kaoke: UpdateWorkspace for the settings save (R1). No message boxes.
  // True only if rime's deploy() succeeded and the deployed lao_karaoke
  // schema opens with schema/schema_id == "lao_karaoke".
  bool DeployAndVerify();
  int DictManagement();
  int SyncUserData();

 private:
  enum class DeployerLock { kDone, kNoMutex, kBusy };
  // The deploy sequence shared by UpdateWorkspace and DeployAndVerify: takes
  // KaokeTypingDeployerMutex (trying again up to `retries` times, 100 ms
  // apart, while another deployer holds it), puts WeaselServer into
  // maintenance mode, runs `work`, releases the mutex, then resumes the
  // service. Shows no message boxes. kNoMutex/kBusy: `work` did not run.
  DeployerLock WithDeployerMutex(int retries, const std::function<void()>& work);
  // Kaoke: shows KaokeSettingsDialog. False if it could not be shown.
  // *style_pending: a style was saved that no deploy has applied yet.
  bool ShowKaokeSettings(bool* style_pending);
};
