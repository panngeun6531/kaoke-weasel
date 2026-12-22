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

// librime records each source file's last-write time in whole seconds
// (__build_info/timestamps, a time_t) and rebuilds only when that number
// changes: a file rewritten within the same second as the version it last
// built from is not rebuilt. So a replaced user file gets a last-write time
// in a later whole second than the file it replaces.
//
// librime converts a file time to time_t as tp - file_clock::now() +
// system_clock::now() (rime/common.h, to_time_t), which can land a few
// microseconds either side of the true time: a time on or next to a whole
// second may be read as either second. So the new time is put in the middle
// of a second (".5"), and that second is the one after old + 0.5 s: at least
// half a second away from anything the old time can be read as.
constexpr ULONGLONG kTicksPerSecond = 10000000ull;  // FILETIME: 100 ns
constexpr ULONGLONG kHalfSecond = kTicksPerSecond / 2;
// The longest the fallback below waits for the clock (the target is at most
// 2 s ahead of an old time in the current second).
constexpr ULONGLONG kMaxWaitTicks = 3 * kTicksPerSecond;

ULONGLONG Ticks(const FILETIME& ft) {
  return (static_cast<ULONGLONG>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
}

FILETIME ToFileTime(ULONGLONG ticks) {
  FILETIME ft;
  ft.dwLowDateTime = static_cast<DWORD>(ticks & 0xFFFFFFFFull);
  ft.dwHighDateTime = static_cast<DWORD>(ticks >> 32);
  return ft;
}

ULONGLONG NowTicks() {
  FILETIME ft;
  ::GetSystemTimeAsFileTime(&ft);
  return Ticks(ft);
}

// The middle of the whole second after the one `old + 0.5 s` is in: a later
// whole second than any `old` can be read as (see kTicksPerSecond). FILETIME
// and time_t seconds line up: 1601 to 1970 is a whole number of seconds.
ULONGLONG LaterSecond(ULONGLONG old) {
  return ((old + kHalfSecond) / kTicksPerSecond + 1) * kTicksPerSecond +
         kHalfSecond;
}

// The last-write time of `path`; false if it does not exist or cannot be
// read.
bool LastWriteTicks(const wchar_t* path, ULONGLONG* ticks) noexcept {
  WIN32_FILE_ATTRIBUTE_DATA data;
  if (!::GetFileAttributesExW(path, GetFileExInfoStandard, &data))
    return false;
  *ticks = Ticks(data.ftLastWriteTime);
  return true;
}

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
// With `min_write_time`, the file's last-write time is then set to the later
// of now and that time, on this handle (our own new file: no link to
// follow); a failure there is left to the caller's check.
bool WriteNewFile(const std::wstring& path, std::string_view bytes,
                  bool* created,
                  const ULONGLONG* min_write_time = nullptr) noexcept {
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
  if (ok && min_write_time) {
    const ULONGLONG now = NowTicks();
    const FILETIME t =
        ToFileTime(now > *min_write_time ? now : *min_write_time);
    ::SetFileTime(h, nullptr, nullptr, &t);
  }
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

namespace {

// "<path>.tmp" with `bytes`, then moved over `path` in one step (a move keeps
// the temporary file's last-write time).
bool ReplaceThroughTmp(const std::filesystem::path& path,
                       const std::wstring& tmp, std::string_view bytes,
                       const ULONGLONG* min_write_time) noexcept {
  // A ".tmp" left by an earlier failure (or a link put there) is removed,
  // never written through: the new one is created with CREATE_NEW.
  ::DeleteFileW(tmp.c_str());
  bool created = false;
  if (!WriteNewFile(tmp, bytes, &created, min_write_time)) {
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

}  // namespace

bool WriteFileAtomic(const std::filesystem::path& path,
                     std::string_view bytes) noexcept {
  std::wstring tmp;
  if (!WithSuffix(path, L".tmp", &tmp)) return false;
  ULONGLONG old = 0;
  if (!LastWriteTicks(path.c_str(), &old))  // a new file: nothing to beat
    return ReplaceThroughTmp(path, tmp, bytes, nullptr);
  // Later, in whole seconds, than the file replaced (see kTicksPerSecond).
  const ULONGLONG min = LaterSecond(old);
  if (!ReplaceThroughTmp(path, tmp, bytes, &min)) return false;
  ULONGLONG now_set = 0;
  if (LastWriteTicks(path.c_str(), &now_set) && now_set >= min) return true;
  // The time did not take (SetFileTime refused, or a file system that keeps
  // its own times). Wait until the clock reaches it (at most about two
  // seconds for an old time in the current second) and write once more, so
  // that the file's own write time is the later second. The new bytes are
  // already in place: this is not a write failure even if the second write
  // fails.
  const ULONGLONG now = NowTicks();
  if (min > now && min - now <= kMaxWaitTicks)
    ::Sleep(static_cast<DWORD>((min - now) / 10000 + 1));
  ReplaceThroughTmp(path, tmp, bytes, nullptr);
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
