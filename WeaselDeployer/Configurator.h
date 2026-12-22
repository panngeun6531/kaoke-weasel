#pragma once

#include <functional>

class UIStyleSettings;

class Configurator {
 public:
  explicit Configurator();

  void Initialize();
  int Run(bool installing);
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
};
