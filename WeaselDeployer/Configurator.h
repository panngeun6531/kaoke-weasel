#pragma once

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
};
