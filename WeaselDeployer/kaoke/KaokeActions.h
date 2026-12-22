// The KaokeDeployer.exe /kaoke-* command-line actions, without the process
// around them (elevation hand-off, mutex, librime): see KaokeCli.cpp. Pure
// C++17, so the unit tests run them with a fake deploy.
#pragma once

#include <cstddef>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace kaoke::settings {

// Exit codes (Global Constraints).
constexpr int kExitDone = 0;
constexpr int kExitFailed = 1;    // write, deploy or I/O failure
constexpr int kExitRefused = 3;   // the user's file is not understood
constexpr int kExitBadInput = 4;  // bad arguments or invalid input

// Largest user file the actions read (lao_karaoke.custom.yaml and
// lao_karaoke_custom_phrase.txt); a bigger one is refused (exit 3).
constexpr size_t kMaxUserFileBytes = 4u * 1024u * 1024u;

struct ActionPaths {
  std::filesystem::path user_dir;    // WeaselUserDataPath()
  std::filesystem::path shared_dir;  // WeaselSharedDataPath()
};

// `args` are the arguments after the program name, e.g.
// {L"/kaoke-select-key", L"enter"}. Accepted, exactly:
//   /kaoke-suggest <full-word> <absolute-out-file>
//   /kaoke-select-key space|enter|both
//   /kaoke-add-phrase <code> <full-word>
// deploy() is called only through SaveAndDeploy. Returns an exit code
// above. Prints and logs nothing. Never throws.
int RunSettingsAction(const std::vector<std::wstring>& args,
                      const ActionPaths& paths,
                      const std::function<bool()>& deploy) noexcept;

}  // namespace kaoke::settings
