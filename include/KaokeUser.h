// Kaoke Typing: who runs this process, and the per-user Windows language list
// entry. Shared by KaokeSetup.exe (machine-wide install, elevated) and
// KaokeServer.exe (runs as the desktop user). See docs/identity.md,
// "Per-user registration".
#pragma once

#include <windows.h>
#include <objbase.h>
#include <wtsapi32.h>
#include <string>
#include <vector>
#include <stdlib.h>
#include <wchar.h>
#include "WeaselConstants.h"

#pragma comment(lib, "wtsapi32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "ole32.lib")

namespace kaoke {

// "<LANGID>:{CLSID}{profile GUID}" for InstallLayoutOrTip: Lao (0x0454),
// the text service CLSID and the language profile GUID (docs/identity.md).
#define KAOKE_LANGUAGE_LIST_ENTRY                                         \
  L"0454:{BCE10CA4-3B61-4005-93F9-B6C972C7C62E}{3B20938B-F624-47A1-B56B-" \
  L"490C9ADEAEB4}"

// HKLM value (32-bit registry view, where the 32-bit KaokeSetup.exe writes):
// a GUID made when Kaoke Typing is installed into an empty HKLM key, kept by
// upgrades, deleted by uninstall.
#define KAOKE_INSTALL_ID_VALUE L"InstallId"
// HKCU value: the InstallId for which KaokeServer.exe already added Kaoke to
// this user's language list.
#define KAOKE_LANGUAGE_LIST_DONE_VALUE L"LanguageListInstallId"

enum class Account {
  // The process runs as the user signed in to its session (elevated or not).
  kDesktopUser = 0,
  // Another account in that session (over-the-shoulder UAC elevation), or
  // the session user could not be compared.
  kOtherAccount = 1,
  // LocalSystem / a service account, or a session without a signed-in user
  // (e.g. session 0): there is no desktop user to act for.
  kNoDesktopUser = 2,
};

inline bool GetProcessUserSid(std::vector<BYTE>& sid) {
  HANDLE token = NULL;
  if (!::OpenProcessToken(::GetCurrentProcess(), TOKEN_QUERY, &token))
    return false;
  DWORD len = 0;
  ::GetTokenInformation(token, TokenUser, NULL, 0, &len);
  bool ok = false;
  if (len > 0) {
    std::vector<BYTE> buf(len);
    if (::GetTokenInformation(token, TokenUser, buf.data(), len, &len)) {
      PSID user = reinterpret_cast<TOKEN_USER*>(buf.data())->User.Sid;
      DWORD sid_len = ::GetLengthSid(user);
      sid.resize(sid_len);
      ok = ::CopySid(sid_len, sid.data(), user) != FALSE;
    }
  }
  ::CloseHandle(token);
  return ok;
}

// True for LocalSystem, LocalService and NetworkService.
inline bool IsServiceAccount(PSID sid) {
  return ::IsWellKnownSid(sid, WinLocalSystemSid) ||
         ::IsWellKnownSid(sid, WinLocalServiceSid) ||
         ::IsWellKnownSid(sid, WinNetworkServiceSid);
}

inline std::wstring WtsSessionString(DWORD session, WTS_INFO_CLASS info) {
  LPWSTR buf = NULL;
  DWORD bytes = 0;
  std::wstring value;
  if (::WTSQuerySessionInformationW(WTS_CURRENT_SERVER_HANDLE, session, info,
                                    &buf, &bytes) &&
      buf != NULL)
    value = buf;
  if (buf != NULL)
    ::WTSFreeMemory(buf);
  return value;
}

// Compares this process's token user with the user signed in to this
// process's session (WTSUserName / WTSDomainName vs LookupAccountSid of the
// token user; the session's user is the one at the desktop, also under
// over-the-shoulder elevation, where the token user is the admin).
inline Account ProcessAccount() {
  std::vector<BYTE> sid;
  if (!GetProcessUserSid(sid))
    return Account::kOtherAccount;
  if (IsServiceAccount(sid.data()))
    return Account::kNoDesktopUser;
  DWORD session = 0;
  if (!::ProcessIdToSessionId(::GetCurrentProcessId(), &session))
    return Account::kOtherAccount;
  const std::wstring session_user = WtsSessionString(session, WTSUserName);
  if (session_user.empty())
    return Account::kNoDesktopUser;
  const std::wstring session_domain = WtsSessionString(session, WTSDomainName);

  WCHAR name[256] = {0};
  WCHAR domain[256] = {0};
  DWORD cch_name = _countof(name);
  DWORD cch_domain = _countof(domain);
  SID_NAME_USE use;
  if (!::LookupAccountSidW(NULL, sid.data(), name, &cch_name, domain,
                           &cch_domain, &use))
    return Account::kOtherAccount;  // cannot tell: act as if it differs
  if (_wcsicmp(name, session_user.c_str()) == 0 &&
      _wcsicmp(domain, session_domain.c_str()) == 0)
    return Account::kDesktopUser;
  return Account::kOtherAccount;
}

// InstallLayoutOrTip(KAOKE_LANGUAGE_LIST_ENTRY, flags) from input.dll. It
// changes the *calling account's* language list (HKCU). Its result is not
// trusted (documented as BOOL, sample code uses HRESULT): callers check the
// list with LaoInLanguageList().
inline void InstallLayoutOrTip(DWORD flags) {
  typedef BOOL(WINAPI * PTF_INSTALLLAYOUTORTIP)(LPCWSTR psz, DWORD dwFlags);
  HMODULE input = ::LoadLibraryW(L"input.dll");
  if (input == NULL)
    return;
  auto fn = reinterpret_cast<PTF_INSTALLLAYOUTORTIP>(
      ::GetProcAddress(input, "InstallLayoutOrTip"));
  if (fn != NULL)
    fn(KAOKE_LANGUAGE_LIST_ENTRY, flags);
  ::FreeLibrary(input);
}
#define KAOKE_ILOT_UNINSTALL 0x00000001

// Whether Kaoke Typing is in the current user's Windows language list, i.e.
// what InstallLayoutOrTip(KAOKE_LANGUAGE_LIST_ENTRY, 0) adds: a value named
// KAOKE_LANGUAGE_LIST_ENTRY (GUID case may differ) under a language subkey
// (e.g. "lo" or "lo-LA") of HKCU\Control Panel\International\User Profile.
// 1: found; 0: the key and a language subkey are readable but the value is
// not there; -1: could not tell (key missing/unreadable, other layout).
inline int LaoInLanguageList() {
  HKEY profile = NULL;
  if (::RegOpenKeyExW(HKEY_CURRENT_USER,
                      L"Control Panel\\International\\User Profile", 0,
                      KEY_ENUMERATE_SUB_KEYS, &profile) != ERROR_SUCCESS)
    return -1;
  int result = -1;
  WCHAR lang[MAX_PATH];
  for (DWORD i = 0; result != 1; ++i) {
    DWORD cch_lang = _countof(lang);
    LSTATUS st = ::RegEnumKeyExW(profile, i, lang, &cch_lang, NULL, NULL,
                                 NULL, NULL);
    if (st == ERROR_MORE_DATA)
      continue;  // name too long: not a language tag
    if (st != ERROR_SUCCESS)
      break;  // ERROR_NO_MORE_ITEMS or an error: stop
    HKEY hlang = NULL;
    if (::RegOpenKeyExW(profile, lang, 0, KEY_QUERY_VALUE, &hlang) !=
        ERROR_SUCCESS)
      continue;
    result = 0;  // at least one language subkey could be read
    WCHAR name[256];
    for (DWORD j = 0;; ++j) {
      DWORD cch_name = _countof(name);
      st = ::RegEnumValueW(hlang, j, name, &cch_name, NULL, NULL, NULL, NULL);
      if (st == ERROR_MORE_DATA)
        continue;  // longer than any "LANGID:{CLSID}{GUID}" name
      if (st != ERROR_SUCCESS)
        break;
      if (_wcsicmp(name, KAOKE_LANGUAGE_LIST_ENTRY) == 0) {
        result = 1;
        break;
      }
    }
    ::RegCloseKey(hlang);
  }
  ::RegCloseKey(profile);
  return result;
}

// HKLM\Software\KaokeTyping\InstallId from the 32-bit view (KaokeSetup.exe
// is 32-bit, so that is where it writes; on 32-bit Windows the flag is
// ignored). Empty if missing.
inline std::wstring ReadInstallId() {
  HKEY key = NULL;
  std::wstring id;
  if (::RegOpenKeyExW(HKEY_LOCAL_MACHINE, WEASEL_REG_KEY, 0,
                      KEY_QUERY_VALUE | KEY_WOW64_32KEY,
                      &key) != ERROR_SUCCESS)
    return id;
  WCHAR value[64] = {0};
  DWORD bytes = sizeof(value) - sizeof(WCHAR);
  DWORD type = 0;
  if (::RegQueryValueExW(key, KAOKE_INSTALL_ID_VALUE, NULL, &type,
                         reinterpret_cast<LPBYTE>(value),
                         &bytes) == ERROR_SUCCESS &&
      type == REG_SZ)
    id = value;
  ::RegCloseKey(key);
  return id;
}

// KaokeSetup.exe (elevated): create InstallId if this install has none yet.
// Returns false only if it is missing and could not be written.
inline bool EnsureInstallId() {
  if (!ReadInstallId().empty())
    return true;
  GUID guid;
  if (FAILED(::CoCreateGuid(&guid)))
    return false;
  WCHAR text[40] = {0};
  if (::StringFromGUID2(guid, text, _countof(text)) == 0)
    return false;
  HKEY key = NULL;
  if (::RegCreateKeyExW(HKEY_LOCAL_MACHINE, WEASEL_REG_KEY, 0, NULL, 0,
                        KEY_SET_VALUE | KEY_WOW64_32KEY, NULL, &key,
                        NULL) != ERROR_SUCCESS)
    return false;
  bool ok = ::RegSetValueExW(key, KAOKE_INSTALL_ID_VALUE, 0, REG_SZ,
                             reinterpret_cast<const BYTE*>(text),
                             static_cast<DWORD>((wcslen(text) + 1) *
                                                sizeof(WCHAR))) ==
            ERROR_SUCCESS;
  ::RegCloseKey(key);
  return ok;
}

// Run as the user at the desktop (KaokeServer.exe, or KaokeSetup.exe when
// the desktop user runs the installer): add Kaoke Typing to this account's
// language list once per installation (InstallId). Once it is in the list
// the HKCU marker records that, so if the user later removes Kaoke from the
// list on purpose it is not added back, not even by an upgrade (which keeps
// InstallId); only a new installation after an uninstall adds it again. If
// the entry could not be added (confirmed absent), the next call tries
// again.
// Returns what LaoInLanguageList() says after the call (1 found, 0 confirmed
// absent, -1 cannot tell), or -1 without doing anything if the marker says
// this installation was already handled for this user.
inline int RegisterLanguageListOnce() {
  std::wstring id = ReadInstallId();
  if (id.empty())
    id = L"none";  // dev or broken install: still only once
  WCHAR done[64] = {0};
  DWORD bytes = sizeof(done) - sizeof(WCHAR);
  if (::RegGetValueW(HKEY_CURRENT_USER, WEASEL_REG_KEY,
                     KAOKE_LANGUAGE_LIST_DONE_VALUE, RRF_RT_REG_SZ, NULL, done,
                     &bytes) == ERROR_SUCCESS &&
      id == done)
    return -1;
  InstallLayoutOrTip(0);
  const int in_list = LaoInLanguageList();
  if (in_list == 0)
    return 0;
  ::RegSetKeyValueW(HKEY_CURRENT_USER, WEASEL_REG_KEY,
                    KAOKE_LANGUAGE_LIST_DONE_VALUE, REG_SZ, id.c_str(),
                    static_cast<DWORD>((id.size() + 1) * sizeof(WCHAR)));
  return in_list;
}

}  // namespace kaoke
