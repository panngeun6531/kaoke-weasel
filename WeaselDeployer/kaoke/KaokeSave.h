// Saving the settings files with a backup, an atomic replace and a rollback
// when the deploy that follows fails (R1). Pure C++17 plus <windows.h> (in
// the .cpp): no ATL/WTL, no librime.
#pragma once

#include <cstddef>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace kaoke::settings {

struct FileChange {
  std::filesystem::path path;
  std::string bytes;
};

enum class SaveOutcome {
  kSaved,                 // written and deployed, or nothing to change
  kWriteFailed,           // a write failed; earlier writes undone, no deploy
  kDeployFailedRestored,  // deploy failed; old files back, second deploy ok
  kRestoreFailed,         // a file could not be put back (after a failed
                          // write or deploy); its old bytes are in ".bak"
  kDeployBusyRestored,    // deploy failed twice (usually another deployer is
                          // busy); old files back on disk, not yet deployed
};

// For each change whose bytes differ from the file on disk: copy the file to
// "<path>.bak" (or remember it was absent), write "<path>.tmp" and move it
// over the file (MoveFileExW, replace + write through). Then deploy().
// - A write fails: the files already written are put back and deploy() is
//   not called: kWriteFailed, or kRestoreFailed if one cannot be put back.
// - deploy() returns false: every file is put back (a file that was absent
//   is deleted) and, only if that worked, deploy() is called once more:
//   kDeployFailedRestored if it succeeds; kRestoreFailed if a file cannot be
//   put back (no second deploy then); kDeployBusyRestored if the files are
//   back but the second deploy fails too.
// When nothing differs, deploy() is not called and the result is kSaved.
// ".bak" files are kept. Never throws; an exception from deploy() counts as
// a failed deploy.
SaveOutcome SaveAndDeploy(const std::vector<FileChange>& changes,
                          const std::function<bool()>& deploy) noexcept;

namespace detail {
// How SaveAndDeploy writes a file (and puts one back): WriteFileAtomic.
using FileWriter =
    std::function<bool(const std::filesystem::path&, std::string_view)>;
// SaveAndDeploy with the writer replaced. For the unit tests only.
SaveOutcome SaveAndDeployWith(const std::vector<FileChange>& changes,
                              const std::function<bool()>& deploy,
                              const FileWriter& write) noexcept;
}  // namespace detail

enum class ReadStatus { kOk, kAbsent, kTooBig, kFailed };

// Reads the whole file into `out` (cleared first). kAbsent if the file or
// its folder does not exist; kTooBig if it is over `max_bytes`; kFailed on
// any other error (including a folder at `path`). Never throws.
ReadStatus ReadFileCapped(const std::filesystem::path& path, size_t max_bytes,
                          std::string* out) noexcept;

// Writes `bytes` to "<path>.tmp" (a new file) and moves it over `path` in
// one step. False on failure; then `path` is unchanged and no ".tmp" is
// left behind (unless it cannot even be deleted). Never throws.
// If `path` existed, the new file's last-write time is in a later whole
// second than the old one's (librime rebuilds only when the whole-second
// time changes): max(now, the middle of the second after old + 0.5 s), or,
// if setting it does not take, by waiting for the clock (at most about two
// seconds) and writing once more. The time may thus be up to about two
// seconds ahead of the clock.
bool WriteFileAtomic(const std::filesystem::path& path,
                     std::string_view bytes) noexcept;

// Like WriteFileAtomic, but the temporary file has a unique name in the same
// folder ("<path>.<pid>-<random>.tmp", created with CREATE_NEW) and no
// existing file is deleted or written except `path` itself. For files the
// caller names (/kaoke-suggest's out-file). Never throws.
bool WriteFileAtomicUnique(const std::filesystem::path& path,
                           std::string_view bytes) noexcept;

}  // namespace kaoke::settings
