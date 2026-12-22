#include "stdafx.h"
#include "KaokeCli.h"

#include <WeaselUtility.h>
#include <KaokeElevation.h>
#include <shellapi.h>

#include <string>
#include <vector>

#include "Configurator.h"
#include "kaoke/KaokeActions.h"

bool IsKaokeCli(LPCWSTR cmdline) {
  if (cmdline == NULL)
    return false;
  while (*cmdline == L' ' || *cmdline == L'\t')
    ++cmdline;
  if (*cmdline == L'"')
    ++cmdline;
  return ::wcsncmp(cmdline, L"/kaoke-", 7) == 0;
}

// The arguments after the program name, as the C runtime would split them,
// without the hand-off marker (the same cut as TakeHandOffMarker on
// lpCmdLine). False if the command line cannot be split.
static bool KaokeArguments(std::vector<std::wstring>* args) {
  args->clear();
  const wchar_t* raw = ::GetCommandLineW();
  if (raw == NULL)
    return false;
  std::vector<wchar_t> line(raw, raw + ::wcslen(raw) + 1);
  kaoke::TakeHandOffMarker(line.data());
  int argc = 0;
  LPWSTR* argv = ::CommandLineToArgvW(line.data(), &argc);
  if (argv == NULL)
    return false;
  bool ok = true;
  try {
    for (int i = 1; i < argc; ++i)
      args->emplace_back(argv[i]);
  } catch (...) {
    ok = false;
  }
  ::LocalFree(argv);
  return ok;
}

int RunKaokeCli(Configurator& configurator) {
  using namespace kaoke::settings;
  try {
    std::vector<std::wstring> args;
    if (!KaokeArguments(&args))
      return kExitFailed;
    // R10: absolute paths, from the user's data folder and the install
    // folder (the folder of this exe), never the current folder.
    const ActionPaths paths{WeaselUserDataPath(), WeaselSharedDataPath()};
    // librime is started only when a save deploys.
    bool initialized = false;
    auto deploy = [&configurator, &initialized]() -> bool {
      if (!initialized) {
        configurator.Initialize();
        initialized = true;
      }
      return configurator.DeployAndVerify();
    };
    return RunSettingsAction(args, paths, deploy);
  } catch (...) {
    return kExitFailed;
  }
}
