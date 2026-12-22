#include "KaokeSave.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cstdio>
#include <cwchar>
#include <random>
#include <utility>

namespace kaoke::settings {

namespace {

// The largest file SaveAndDeploy reads to compare it and to restore it.
constexpr size_t kMaxSavedFileBytes = 64u * 1024u * 1024u;

// ReadFile and WriteFile take a DWORD count: work in chunks below that.
constexpr size_t kChunk = 1u << 30;

bool WithSuffix(const std::filesystem::path& p, const wchar_t* suffix,
                std::wstring* out) noexcept {
  try {
    *out = p.native();
    *out += suffix;
    return true;
  } catch (...) {
    return false;
  }
}

// Creates `path`, which must not exist, with `bytes`, flushed to disk.
// `*created` says whether the file was created (and so is ours to delete).
bool WriteNewFile(const std::wstring& path, std::string_view bytes,
                  bool* created) noexcept {
  *created = false;
  HANDLE h = ::CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) return false;
  *created = true;
  bool ok = true;
  size_t done = 0;
  while (ok && done < bytes.size()) {
    const size_t left = bytes.size() - done;
    const DWORD chunk = static_cast<DWORD>(left > kChunk ? kChunk : left);
    DWORD written = 0;
    ok = ::WriteFile(h, bytes.data() + done, chunk, &written, nullptr) &&
         written == chunk;
    done += written;
  }
  if (ok) ok = ::FlushFileBuffers(h) != FALSE;
  if (!::CloseHandle(h)) ok = false;
  return ok;
}

// Writes `bytes` to "<path>.bak", replacing any old one. Written from the
// bytes just read (the file as compared), never through a link left at the
// ".bak" name: an old ".bak" is deleted first and a new file created.
bool WriteBackup(const std::filesystem::path& path,
                 std::string_view bytes) noexcept {
  std::wstring bak;
  if (!WithSuffix(path, L".bak", &bak)) return false;
  ::DeleteFileW(bak.c_str());
  bool created = false;
  if (WriteNewFile(bak, bytes, &created)) return true;
  if (created) ::DeleteFileW(bak.c_str());
  return false;
}

bool CallWriter(const detail::FileWriter& write,
                const std::filesystem::path& path,
                std::string_view bytes) noexcept {
  try {
    return write && write(path, bytes);
  } catch (...) {
    return false;
  }
}

struct Pending {
  const FileChange* change;
  bool existed;
  std::string old;  // the bytes on disk before the save
};

// Puts back the first `count` files of `pending`, last first: the old bytes
// through `write` (tmp-and-replace), or deleted if there was no file. Tries
// every file even after a failure.
bool Restore(const std::vector<Pending>& pending, size_t count,
             const detail::FileWriter& write) noexcept {
  bool ok = true;
  for (size_t i = count; i-- > 0;) {
    const Pending& p = pending[i];
    if (p.existed) {
      if (!CallWriter(write, p.change->path, p.old)) ok = false;
    } else if (!::DeleteFileW(p.change->path.c_str())) {
      const DWORD e = ::GetLastError();
      if (e != ERROR_FILE_NOT_FOUND && e != ERROR_PATH_NOT_FOUND) ok = false;
    }
  }
  return ok;
}

bool CallDeploy(const std::function<bool()>& deploy) noexcept {
  try {
    return deploy && deploy();
  } catch (...) {
    return false;
  }
}

}  // namespace

ReadStatus ReadFileCapped(const std::filesystem::path& path, size_t max_bytes,
                          std::string* out) noexcept {
  out->clear();
  HANDLE h = ::CreateFileW(path.c_str(), GENERIC_READ,
                           FILE_SHARE_READ | FILE_SHARE_WRITE |
                               FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL,
                           nullptr);
  if (h == INVALID_HANDLE_VALUE) {
    const DWORD e = ::GetLastError();
    return e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND
               ? ReadStatus::kAbsent
               : ReadStatus::kFailed;
  }
  ReadStatus status = ReadStatus::kOk;
  LARGE_INTEGER size;
  size.QuadPart = 0;
  if (!::GetFileSizeEx(h, &size) || size.QuadPart < 0) {
    status = ReadStatus::kFailed;
  } else if (static_cast<unsigned long long>(size.QuadPart) >
             static_cast<unsigned long long>(max_bytes)) {
    status = ReadStatus::kTooBig;
  } else {
    try {
      out->resize(static_cast<size_t>(size.QuadPart));
    } catch (...) {
      status = ReadStatus::kFailed;
    }
    size_t done = 0;
    while (status == ReadStatus::kOk && done < out->size()) {
      const size_t left = out->size() - done;
      const DWORD chunk = static_cast<DWORD>(left > kChunk ? kChunk : left);
      DWORD got = 0;
      if (!::ReadFile(h, &(*out)[done], chunk, &got, nullptr)) {
        status = ReadStatus::kFailed;
      } else if (got == 0) {
        out->resize(done);  // the file got shorter while being read
      }
      done += got;
    }
  }
  ::CloseHandle(h);
  if (status != ReadStatus::kOk) out->clear();
  return status;
}

bool WriteFileAtomic(const std::filesystem::path& path,
                     std::string_view bytes) noexcept {
  std::wstring tmp;
  if (!WithSuffix(path, L".tmp", &tmp)) return false;
  // A ".tmp" left by an earlier failure (or a link put there) is removed,
  // never written through: the new one is created with CREATE_NEW.
  ::DeleteFileW(tmp.c_str());
  bool created = false;
  if (!WriteNewFile(tmp, bytes, &created)) {
    if (created) ::DeleteFileW(tmp.c_str());
    return false;
  }
  if (!::MoveFileExW(tmp.c_str(), path.c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
    ::DeleteFileW(tmp.c_str());
    return false;
  }
  return true;
}

bool WriteFileAtomicUnique(const std::filesystem::path& path,
                           std::string_view bytes) noexcept {
  std::wstring tmp;
  bool created = false;
  try {
    std::random_device rd;
    for (int attempt = 0; attempt < 8 && !created; ++attempt) {
      const unsigned long long r =
          (static_cast<unsigned long long>(rd()) << 32) ^ rd();
      wchar_t suffix[64];
      if (::swprintf_s(suffix, sizeof(suffix) / sizeof(suffix[0]),
                       L".%lu-%016llx.tmp", ::GetCurrentProcessId(), r) < 0)
        return false;
      if (!WithSuffix(path, suffix, &tmp)) return false;
      // Never deletes or opens an existing file: CREATE_NEW, and on a name
      // clash another name.
      if (WriteNewFile(tmp, bytes, &created)) break;
      if (created) {
        ::DeleteFileW(tmp.c_str());
        return false;
      }
      if (::GetLastError() != ERROR_FILE_EXISTS &&
          ::GetLastError() != ERROR_ALREADY_EXISTS)
        return false;
    }
  } catch (...) {
    if (created) ::DeleteFileW(tmp.c_str());
    return false;
  }
  if (!created) return false;
  if (!::MoveFileExW(tmp.c_str(), path.c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
    ::DeleteFileW(tmp.c_str());
    return false;
  }
  return true;
}

SaveOutcome SaveAndDeploy(const std::vector<FileChange>& changes,
                          const std::function<bool()>& deploy) noexcept {
  return detail::SaveAndDeployWith(changes, deploy, &WriteFileAtomic);
}

SaveOutcome detail::SaveAndDeployWith(const std::vector<FileChange>& changes,
                                      const std::function<bool()>& deploy,
                                      const FileWriter& write) noexcept {
  // Read every file first: nothing is written if one cannot be read.
  std::vector<Pending> pending;
  try {
    pending.reserve(changes.size());
    for (const FileChange& c : changes) {
      Pending p{&c, true, std::string()};
      const ReadStatus status = ReadFileCapped(c.path, kMaxSavedFileBytes, &p.old);
      if (status == ReadStatus::kAbsent) {
        p.existed = false;
      } else if (status != ReadStatus::kOk) {
        return SaveOutcome::kWriteFailed;
      } else if (p.old == c.bytes) {
        continue;  // unchanged: skipped
      }
      pending.push_back(std::move(p));
    }
  } catch (...) {
    return SaveOutcome::kWriteFailed;
  }
  if (pending.empty()) return SaveOutcome::kSaved;

  for (size_t i = 0; i < pending.size(); ++i) {
    const Pending& p = pending[i];
    const bool ok = (!p.existed || WriteBackup(p.change->path, p.old)) &&
                    CallWriter(write, p.change->path, p.change->bytes);
    if (!ok) {
      // File i is unchanged (the replace is one step); undo those before it.
      return Restore(pending, i, write) ? SaveOutcome::kWriteFailed
                                        : SaveOutcome::kRestoreFailed;
    }
  }

  if (CallDeploy(deploy)) return SaveOutcome::kSaved;
  // A file that cannot be put back would only be deployed again as it is
  // now: no second deploy then.
  if (!Restore(pending, pending.size(), write))
    return SaveOutcome::kRestoreFailed;
  return CallDeploy(deploy) ? SaveOutcome::kDeployFailedRestored
                            : SaveOutcome::kDeployBusyRestored;
}

}  // namespace kaoke::settings
