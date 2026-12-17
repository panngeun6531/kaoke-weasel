// Kaoke Typing (FIELD-4): KaokeServer.exe's record of why it does not
// serve, stops serving or exits, so that field logs show why a server ended.
//
// Weasel's LOG() is compiled out (WEASEL_ENABLE_LOGGING is not defined, so
// include/logging.h uses no_logging.h) and rime.dll does not export glog,
// so the server cannot write into RIME's glog files. It appends one line per
// event to KaokeServer.log in the same folder (WeaselLogPath(), i.e.
// %TEMP%\rime.kaoke, next to RIME's rime.weasel.*.log files; RIME's
// CleanOldLogs only removes rime.weasel.* files) and sends every line to
// OutputDebugString as well. Header-only.
#pragma once

#include <windows.h>
#include <cstdio>
#include <string>
#include <vector>
#include <WeaselIPC.h>
#include <WeaselUtility.h>

namespace kaoke {

// KaokeServer.log is renamed to KaokeServer.log.old once it is this large.
constexpr ULONGLONG kServerLogMaxBytes = 512 * 1024;

// Whether this process may write the log file. Only an ordinary user
// process: not one elevated through UAC (L1: a High-integrity process must
// not write into a folder that Medium code of the user controls, where a
// junction could send the write elsewhere), not LocalSystem or another
// System-integrity process (its %TEMP% can be C:\Windows\Temp, which users
// can write to), and not a sandboxed one (it cannot reach the user's %TEMP%
// anyway). Those only use OutputDebugString.
inline bool ServerLogToFile() {
  static const bool allowed = [] {
    HANDLE token = NULL;
    if (!::OpenProcessToken(::GetCurrentProcess(), TOKEN_QUERY, &token))
      return false;
    bool ok = weasel::TokenSandboxState(token) == 0;
    TOKEN_ELEVATION_TYPE type = TokenElevationTypeDefault;
    DWORD len = 0;
    if (ok && (!::GetTokenInformation(token, TokenElevationType, &type,
                                      sizeof(type), &len) ||
               type == TokenElevationTypeFull))
      ok = false;
    if (ok) {
      len = 0;
      ::GetTokenInformation(token, TokenIntegrityLevel, NULL, 0, &len);
      std::vector<BYTE> info(len);
      if (len == 0 || !::GetTokenInformation(token, TokenIntegrityLevel,
                                             info.data(), len, &len)) {
        ok = false;
      } else {
        PSID label =
            reinterpret_cast<TOKEN_MANDATORY_LABEL*>(info.data())->Label.Sid;
        UCHAR count = *::GetSidSubAuthorityCount(label);
        ok = count > 0 && *::GetSidSubAuthority(label, count - 1) <
                              SECURITY_MANDATORY_SYSTEM_RID;
      }
    }
    ::CloseHandle(token);
    return ok;
  }();
  return allowed;
}

// "<local time> pid <pid> <level> <what>" to KaokeServer.log (if allowed)
// and "KaokeServer: <what>" to OutputDebugString. Never throws; a line that
// cannot be written is dropped.
inline void ServerLog(const wchar_t* level, const std::wstring& what) noexcept {
  try {
    ::OutputDebugStringW((L"KaokeServer: " + what + L"\n").c_str());
    if (!ServerLogToFile())
      return;
    SYSTEMTIME t = {};
    ::GetLocalTime(&t);
    wchar_t stamp[96] = {0};
    swprintf_s(stamp, _countof(stamp),
               L"%04u-%02u-%02u %02u:%02u:%02u.%03u pid %lu %ls ",
               t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond,
               t.wMilliseconds, ::GetCurrentProcessId(), level);
    const std::wstring text = stamp + what + L"\r\n";
    const int n = ::WideCharToMultiByte(CP_UTF8, 0, text.c_str(),
                                        static_cast<int>(text.size()), NULL,
                                        0, NULL, NULL);
    if (n <= 0)
      return;
    std::string utf8(static_cast<size_t>(n), '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, text.c_str(),
                          static_cast<int>(text.size()), &utf8[0], n, NULL,
                          NULL);
    const std::wstring path = (WeaselLogPath() / L"KaokeServer.log").wstring();
    WIN32_FILE_ATTRIBUTE_DATA info = {};
    if (::GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &info) &&
        ((static_cast<ULONGLONG>(info.nFileSizeHigh) << 32) |
         info.nFileSizeLow) > kServerLogMaxBytes)
      ::MoveFileExW(path.c_str(), (path + L".old").c_str(),
                    MOVEFILE_REPLACE_EXISTING);
    // FILE_APPEND_DATA only: every write goes to the end, also when several
    // servers (a plain start that exits, a /restart) write at once.
    HANDLE file = ::CreateFileW(
        path.c_str(), FILE_APPEND_DATA,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
        OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE)
      return;
    DWORD written = 0;
    ::WriteFile(file, utf8.data(), static_cast<DWORD>(utf8.size()), &written,
                NULL);
    ::CloseHandle(file);
  } catch (...) {
  }
}

inline void ServerLogInfo(const std::wstring& what) noexcept {
  ServerLog(L"INFO", what);
}

inline void ServerLogWarning(const std::wstring& what) noexcept {
  ServerLog(L"WARNING", what);
}

}  // namespace kaoke
