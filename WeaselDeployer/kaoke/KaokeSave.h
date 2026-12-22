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
  kRestoreFailed,         // deploy failed, and the restore or redeploy too
};

// For each change whose bytes differ from the file on disk: copy the file to
// "<path>.bak" (or remember it was absent), write "<path>.tmp" and move it
// over the file (MoveFileExW, replace + write through). Then deploy(). If
// deploy() returns false, every file is put back (a file that was absent is
// deleted) and deploy() is called once more. When nothing differs, deploy()
// is not called and the result is kSaved. ".bak" files are kept. Never
// throws; an exception from deploy() counts as a failed deploy.
SaveOutcome SaveAndDeploy(const std::vector<FileChange>& changes,
                          const std::function<bool()>& deploy) noexcept;

enum class ReadStatus { kOk, kAbsent, kTooBig, kFailed };

// Reads the whole file into `out` (cleared first). kAbsent if the file or
// its folder does not exist; kTooBig if it is over `max_bytes`; kFailed on
// any other error (including a folder at `path`). Never throws.
ReadStatus ReadFileCapped(const std::filesystem::path& path, size_t max_bytes,
                          std::string* out) noexcept;

// Writes `bytes` to "<path>.tmp" (a new file) and moves it over `path` in
// one step. False on failure; then `path` is unchanged and no ".tmp" is
// left behind (unless it cannot even be deleted). Never throws.
bool WriteFileAtomic(const std::filesystem::path& path,
                     std::string_view bytes) noexcept;

}  // namespace kaoke::settings
