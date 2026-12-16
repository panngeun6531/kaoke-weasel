#include "stdafx.h"
#include <string>
#include <vector>
#include <msctf.h>
#include <strsafe.h>
#include <StringAlgorithm.hpp>
#include <WeaselConstants.h>
#include <WeaselUtility.h>
#include <KaokeUser.h>
#include "InstallOptionsDlg.h"

// {BCE10CA4-3B61-4005-93F9-B6C972C7C62E}
static const GUID c_clsidTextService = {
    0xbce10ca4,
    0x3b61,
    0x4005,
    {0x93, 0xf9, 0xb6, 0xc9, 0x72, 0xc7, 0xc6, 0x2e}};

// {3B20938B-F624-47A1-B56B-490C9ADEAEB4}
static const GUID c_guidProfile = {
    0x3b20938b,
    0xf624,
    0x47a1,
    {0xb5, 0x6b, 0x49, 0x0c, 0x9a, 0xde, 0xae, 0xb4}};

// Kaoke Typing registers one TSF profile only: Lao (lo-LA), LANGID 0x0454
// (MAKELANGID(LANG_LAO, SUBLANG_LAO_LAO)). No legacy IMM32 .ime is installed.
// The language-list entry "0454:{CLSID}{PROFILE}" (InstallLayoutOrTip) is
// KAOKE_LANGUAGE_LIST_ENTRY in include/KaokeUser.h.
#define TEXTSERVICE_LANGID MAKELANGID(LANG_LAO, SUBLANG_LAO_LAO)

#define WEASEL_WER_KEY                            \
  L"SOFTWARE\\Microsoft\\Windows\\Windows Error " \
  L"Reporting\\LocalDumps\\KaokeServer.exe"

// Kaoke (FIELD-3): copy_file/delete_file rename a DLL that is in use to
// <file>.old.<n> and delete that at the next restart. Remove such leftovers
// of earlier installs now where possible, else at the next restart. `file` is
// always one of our own DLL paths, so only our own names are touched.
static void remove_old_copies(const std::wstring& file) {
  for (int i = 0; i < 10; ++i) {
    std::wstring old = file + L".old." + std::to_wstring(i);
    if (GetFileAttributesW(old.c_str()) == INVALID_FILE_ATTRIBUTES)
      continue;
    if (!DeleteFileW(old.c_str()))
      MoveFileExW(old.c_str(), NULL, MOVEFILE_DELAY_UNTIL_REBOOT);
  }
}

BOOL copy_file(const std::wstring& src, const std::wstring& dest) {
  remove_old_copies(dest);
  BOOL ret = CopyFile(src.c_str(), dest.c_str(), FALSE);
  if (!ret) {
    for (int i = 0; i < 10; ++i) {
      std::wstring old = dest + L".old." + std::to_wstring(i);
      if (MoveFileEx(dest.c_str(), old.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        MoveFileEx(old.c_str(), NULL, MOVEFILE_DELAY_UNTIL_REBOOT);
        break;
      }
    }
    ret = CopyFile(src.c_str(), dest.c_str(), FALSE);
  }
  return ret;
}

// TRUE if `file` is gone, renamed away, or will be deleted at the next
// restart.
BOOL delete_file(const std::wstring& file) {
  remove_old_copies(file);
  if (DeleteFile(file.c_str()))
    return TRUE;
  const DWORD err = GetLastError();
  if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND)
    return TRUE;
  for (int i = 0; i < 10; ++i) {
    std::wstring old = file + L".old." + std::to_wstring(i);
    if (MoveFileEx(file.c_str(), old.c_str(), MOVEFILE_REPLACE_EXISTING)) {
      MoveFileEx(old.c_str(), NULL, MOVEFILE_DELAY_UNTIL_REBOOT);
      return TRUE;
    }
  }
  // Kaoke: not even a rename worked: delete it at the next restart.
  return MoveFileEx(file.c_str(), NULL, MOVEFILE_DELAY_UNTIL_REBOOT);
}

typedef BOOL(WINAPI* PISWOW64P2)(HANDLE, USHORT*, USHORT*);
BOOL is_arm64_machine() {
  PISWOW64P2 fnIsWow64Process2 = (PISWOW64P2)GetProcAddress(
      GetModuleHandle(_T("kernel32.dll")), "IsWow64Process2");

  if (fnIsWow64Process2 == NULL) {
    return FALSE;
  }

  USHORT processMachine;
  USHORT nativeMachine;

  if (!fnIsWow64Process2(GetCurrentProcess(), &processMachine,
                         &nativeMachine)) {
    return FALSE;
  }
  return nativeMachine == IMAGE_FILE_MACHINE_ARM64;
}

typedef HRESULT(WINAPI* PISWOWGMS)(USHORT, BOOL*);
typedef UINT(WINAPI* PGSW64DIR2)(LPWSTR, UINT, WORD);
INT get_wow_arm32_system_dir(LPWSTR lpBuffer, UINT uSize) {
  PISWOWGMS fnIsWow64GuestMachineSupported = (PISWOWGMS)GetProcAddress(
      GetModuleHandle(_T("kernel32.dll")), "IsWow64GuestMachineSupported");
  PGSW64DIR2 fnGetSystemWow64Directory2W = (PGSW64DIR2)GetProcAddress(
      GetModuleHandle(_T("kernelbase.dll")), "GetSystemWow64Directory2W");

  if (fnIsWow64GuestMachineSupported == NULL ||
      fnGetSystemWow64Directory2W == NULL) {
    return 0;
  }

  BOOL supported;
  if (fnIsWow64GuestMachineSupported(IMAGE_FILE_MACHINE_ARMNT, &supported) !=
      S_OK) {
    return 0;
  }

  if (!supported) {
    return 0;
  }

  return fnGetSystemWow64Directory2W(lpBuffer, uSize, IMAGE_FILE_MACHINE_ARMNT);
}

typedef int (*ime_register_func)(const std::wstring& ime_path,
                                 bool register_ime,
                                 bool is_wow64,
                                 bool is_wowarm,
                                 bool silent);

int install_ime_file(std::wstring& srcPath,
                     const std::wstring& ext,
                     bool silent,
                     ime_register_func func) {
  WCHAR path[MAX_PATH];
  GetModuleFileNameW(GetModuleHandle(NULL), path, _countof(path));

  std::wstring srcFileName = L"kaoke";

  srcFileName += ext;
  WCHAR drive[_MAX_DRIVE];
  WCHAR dir[_MAX_DIR];
  _wsplitpath_s(path, drive, _countof(drive), dir, _countof(dir), NULL, 0, NULL,
                0);
  srcPath = std::wstring(drive) + dir + srcFileName;

  GetSystemDirectoryW(path, _countof(path));
  std::wstring destPath = std::wstring(path) + L"\\kaoke" + ext;

  int retval = 0;
  // 复制 .dll 到系统目录
  if (!copy_file(srcPath, destPath)) {
    MSG_NOT_SILENT_ID_CAP(silent, destPath.c_str(), IDS_STR_INSTALL_FAILED,
                          MB_ICONERROR | MB_OK);
    return 1;
  }
  retval += func(destPath, true, false, false, silent);
  if (is_wow64()) {
    PVOID OldValue = NULL;
    // PW64DW64FR fnWow64DisableWow64FsRedirection =
    // (PW64DW64FR)GetProcAddress(GetModuleHandle(_T("kernel32.dll")),
    // "Wow64DisableWow64FsRedirection"); PW64RW64FR
    // fnWow64RevertWow64FsRedirection =
    // (PW64RW64FR)GetProcAddress(GetModuleHandle(_T("kernel32.dll")),
    // "Wow64RevertWow64FsRedirection");
    if (Wow64DisableWow64FsRedirection(&OldValue) == FALSE) {
      MSG_NOT_SILENT_BY_IDS(silent, IDS_STR_ERRCANCELFSREDIRECT,
                            IDS_STR_INSTALL_FAILED, MB_ICONERROR | MB_OK);
      return 1;
    }

    if (is_arm64_machine()) {
      WCHAR sysarm32[MAX_PATH];
      if (get_wow_arm32_system_dir(sysarm32, _countof(sysarm32)) > 0) {
        // Install the ARM32 version if ARM32 WOW is supported （lower than
        // Windows 11 24H2).
        std::wstring srcPathARM32 = srcPath;
        ireplace_last(srcPathARM32, ext, L"ARM" + ext);

        std::wstring destPathARM32 = std::wstring(sysarm32) + L"\\kaoke" + ext;
        if (!copy_file(srcPathARM32, destPathARM32)) {
          MSG_NOT_SILENT_ID_CAP(silent, destPathARM32.c_str(),
                                IDS_STR_INSTALL_FAILED, MB_ICONERROR | MB_OK);
          return 1;
        }
        retval += func(destPathARM32, true, true, true, silent);
      }

      // Then install the ARM64 (and x64) version.
      // On ARM64 kaoke.dll is an ARM64X redirection DLL (kaokeARM64X).
      // When loaded, it will be redirected to kaokeARM64.dll on ARM64
      // processes, and kaokex64.dll on x64 processes. So we need a total
      // of three files.

      std::wstring srcPathX64 = srcPath;
      std::wstring destPathX64 = destPath;
      ireplace_last(srcPathX64, ext, L"x64" + ext);
      ireplace_last(destPathX64, ext, L"x64" + ext);
      if (!copy_file(srcPathX64, destPathX64)) {
        MSG_NOT_SILENT_ID_CAP(silent, destPathX64.c_str(),
                              IDS_STR_INSTALL_FAILED, MB_ICONERROR | MB_OK);
        return 1;
      }

      std::wstring srcPathARM64 = srcPath;
      std::wstring destPathARM64 = destPath;
      ireplace_last(srcPathARM64, ext, L"ARM64" + ext);
      ireplace_last(destPathARM64, ext, L"ARM64" + ext);
      if (!copy_file(srcPathARM64, destPathARM64)) {
        MSG_NOT_SILENT_ID_CAP(silent, destPathARM64.c_str(),
                              IDS_STR_INSTALL_FAILED, MB_ICONERROR | MB_OK);
        return 1;
      }

      // kaokeARM64X is just a redirector.
      srcPath = std::wstring(drive) + dir + L"kaokeARM64X" + ext;
    } else {
      ireplace_last(srcPath, ext, L"x64" + ext);
    }

    if (!copy_file(srcPath, destPath)) {
      MSG_NOT_SILENT_ID_CAP(silent, destPath.c_str(), IDS_STR_INSTALL_FAILED,
                            MB_ICONERROR | MB_OK);
      return 1;
    }
    retval += func(destPath, true, true, false, silent);
    if (Wow64RevertWow64FsRedirection(OldValue) == FALSE) {
      MSG_NOT_SILENT_BY_IDS(silent, IDS_STR_ERRRECOVERFSREDIRECT,
                            IDS_STR_INSTALL_FAILED, MB_ICONERROR | MB_OK);
      return 1;
    }
  }
  return retval;
}

int uninstall_ime_file(const std::wstring& ext,
                       bool silent,
                       ime_register_func func) {
  int retval = 0;
  WCHAR path[MAX_PATH];
  GetSystemDirectoryW(path, _countof(path));
  std::wstring imePath(path);
  imePath += L"\\kaoke" + ext;
  // KaokeSetup is 32-bit: on 64-bit Windows this is the SysWOW64 copy (the
  // 32-bit DLL), elsewhere the only one. The files are removed (or left to
  // the next restart) even if unregistering fails; uninstall() then deletes
  // our registry keys directly.
  retval += func(imePath, false, false, false, silent);
  if (!delete_file(imePath))
    retval += 1;
  if (is_wow64()) {
    PVOID OldValue = NULL;
    if (Wow64DisableWow64FsRedirection(&OldValue) == FALSE) {
      MSG_NOT_SILENT_BY_IDS(silent, IDS_STR_ERRCANCELFSREDIRECT,
                            IDS_STR_UNINSTALL_FAILED, MB_ICONERROR | MB_OK);
      return 1;
    }

    // Kaoke (FIELD-3): unregister the native DLL with redirection off, as
    // install_ime_file registers it: the native regsvr32 on the real
    // System32\kaoke.dll, before any of its files are deleted (on ARM64 it
    // redirects to kaokeARM64.dll / kaokex64.dll). Upstream made this call
    // before turning redirection off, so the 32-bit regsvr32 tried the
    // SysWOW64 copy deleted just above, failed silently, and the 64-bit
    // CLSID and TIP registration stayed behind.
    retval += func(imePath, false, true, false, silent);

    if (is_arm64_machine()) {
      WCHAR sysarm32[MAX_PATH];
      if (get_wow_arm32_system_dir(sysarm32, _countof(sysarm32)) > 0) {
        std::wstring imePathARM32 = std::wstring(sysarm32) + L"\\kaoke" + ext;
        retval += func(imePathARM32, false, true, true, silent);
        if (!delete_file(imePathARM32))
          retval += 1;
      }

      std::wstring imePathX64 = imePath;
      ireplace_last(imePathX64, ext, L"x64" + ext);
      if (!delete_file(imePathX64))
        retval += 1;

      std::wstring imePathARM64 = imePath;
      ireplace_last(imePathARM64, ext, L"ARM64" + ext);
      if (!delete_file(imePathARM64))
        retval += 1;
    }

    if (!delete_file(imePath))
      retval += 1;
    if (Wow64RevertWow64FsRedirection(OldValue) == FALSE) {
      MSG_NOT_SILENT_BY_IDS(silent, IDS_STR_ERRRECOVERFSREDIRECT,
                            IDS_STR_UNINSTALL_FAILED, MB_ICONERROR | MB_OK);
      return 1;
    }
  }
  return retval;
}

void enable_profile(BOOL fEnable) {
  HRESULT hr;
  ITfInputProcessorProfiles* pProfiles = NULL;

  hr = CoCreateInstance(CLSID_TF_InputProcessorProfiles, NULL,
                        CLSCTX_INPROC_SERVER, IID_ITfInputProcessorProfiles,
                        (LPVOID*)&pProfiles);

  if (SUCCEEDED(hr)) {
    LANGID lang_id = TEXTSERVICE_LANGID;
    if (fEnable) {
      pProfiles->EnableLanguageProfile(c_clsidTextService, lang_id,
                                       c_guidProfile, fEnable);
      pProfiles->EnableLanguageProfileByDefault(c_clsidTextService, lang_id,
                                                c_guidProfile, fEnable);
    } else {
      pProfiles->RemoveLanguageProfile(c_clsidTextService, lang_id,
                                       c_guidProfile);
    }

    pProfiles->Release();
  }
}

// 注册TSF输入法
int register_text_service(const std::wstring& tsf_path,
                          bool register_ime,
                          bool is_wow64,
                          bool is_wowarm32,
                          bool silent) {
  using RegisterServerFunction = HRESULT(STDAPICALLTYPE*)();

  if (!register_ime)
    enable_profile(FALSE);

  std::wstring params = L" \"" + tsf_path + L"\"";
  if (!register_ime) {
    params = L" /u " + params;  // unregister
  }
  // if (silent)  // always silent
  { params = L" /s " + params; }

  std::wstring app = L"regsvr32.exe";
  if (is_wowarm32) {
    WCHAR sysarm32[MAX_PATH];
    get_wow_arm32_system_dir(sysarm32, _countof(sysarm32));

    app = std::wstring(sysarm32) + L"\\" + app;
  }

  SHELLEXECUTEINFOW shExInfo = {0};
  shExInfo.cbSize = sizeof(shExInfo);
  shExInfo.fMask = SEE_MASK_NOCLOSEPROCESS;
  shExInfo.hwnd = 0;
  shExInfo.lpVerb = L"open";               // Operation to perform
  shExInfo.lpFile = app.c_str();           // Application to start
  shExInfo.lpParameters = params.c_str();  // Additional parameters
  shExInfo.lpDirectory = 0;
  shExInfo.nShow = SW_SHOW;
  shExInfo.hInstApp = 0;
  DWORD exit_code = 0;
  BOOL started = ShellExecuteExW(&shExInfo);
  if (started && shExInfo.hProcess != NULL) {
    WaitForSingleObject(shExInfo.hProcess, INFINITE);
    if (!GetExitCodeProcess(shExInfo.hProcess, &exit_code))
      exit_code = 1;  // unknown: treat as failed
    CloseHandle(shExInfo.hProcess);
  }
  // Kaoke: regsvr32's exit code was ignored, so a failed DllRegisterServer
  // (which unregisters the text service again) still looked like a working
  // install. A failed registration is an install failure; a failed
  // unregistration makes KaokeSetup /u fail (FIELD-3), after uninstall() has
  // deleted our keys directly.
  if (!started || exit_code != 0) {
    WCHAR msg[512];
    CString str;
    str.LoadStringW(IDS_STR_ERRREGTSF);
    StringCchPrintfW(msg, _countof(msg), str, params.c_str());
    // StringCchPrintfW(msg, _countof(msg), L"註冊輸入法錯誤 regsvr32.exe %s",
    // params.c_str()); if (!silent) MessageBoxW(NULL, msg, L"安装/卸載失败",
    // MB_ICONERROR | MB_OK);
    MSG_NOT_SILENT_ID_CAP(silent, msg, IDS_STR_INORUN_FAILED,
                          MB_ICONERROR | MB_OK);
    return 1;
  }

  if (register_ime)
    enable_profile(TRUE);

  return 0;
}

int install(bool silent) {
  std::wstring ime_src_path;
  int retval = 0;
  retval += install_ime_file(ime_src_path, L".dll", silent,
                             &register_text_service);
  // The TSF DLL is not (fully) registered: do not point the language list at
  // it or record the install. install_ime_file reported the error.
  if (retval)
    return 1;

  // 写注册表
  WCHAR drive[_MAX_DRIVE];
  WCHAR dir[_MAX_DIR];
  _wsplitpath_s(ime_src_path.c_str(), drive, _countof(drive), dir,
                _countof(dir), NULL, 0, NULL, 0);
  std::wstring rootDir = std::wstring(drive) + dir;
  rootDir.pop_back();
  auto ret = SetRegKeyValue(HKEY_LOCAL_MACHINE, WEASEL_REG_KEY, L"WeaselRoot",
                            rootDir.c_str(), REG_SZ);
  if (FAILED(HRESULT_FROM_WIN32(ret))) {
    MSG_NOT_SILENT_BY_IDS(silent, IDS_STR_ERRWRITEWEASELROOT,
                          IDS_STR_INSTALL_FAILED, MB_ICONERROR | MB_OK);
    return 1;
  }

  const std::wstring executable = L"KaokeServer.exe";
  ret = SetRegKeyValue(HKEY_LOCAL_MACHINE, WEASEL_REG_KEY, L"ServerExecutable",
                       executable.c_str(), REG_SZ);
  if (FAILED(HRESULT_FROM_WIN32(ret))) {
    MSG_NOT_SILENT_BY_IDS(silent, IDS_STR_ERRREGIMEWRITESVREXE,
                          IDS_STR_INSTALL_FAILED, MB_ICONERROR | MB_OK);
    return 1;
  }

  // Marks this installation (kept by upgrades, new after an uninstall);
  // KaokeServer.exe adds Kaoke to each user's language list once per
  // InstallId (include/KaokeUser.h, RegisterLanguageListOnce).
  if (!kaoke::EnsureInstallId()) {
    MSG_NOT_SILENT_BY_IDS(silent, IDS_STR_ERRWRITEWEASELROOT,
                          IDS_STR_INSTALL_FAILED, MB_ICONERROR | MB_OK);
    return 1;
  }

  // The language list is per user (HKCU) and InstallLayoutOrTip changes the
  // *calling* account's list. Do it here only when this process runs as the
  // user at the desktop (e.g. an admin elevating themselves). As SYSTEM
  // (/S deployment) or as another admin (over-the-shoulder UAC) it would
  // land in the wrong account's list: KaokeServer.exe, which runs as the
  // user, adds it at its next start instead (I1). Through the same
  // once-per-installation marker as the server, so an upgrade (/s) does not
  // add Kaoke back for a user who removed it.
  // https://learn.microsoft.com/windows/win32/tsf/installlayoutortip
  int in_list = -1;  // -1: cannot tell / already done / not this account's
  if (kaoke::ProcessAccount() == kaoke::Account::kDesktopUser)
    in_list = kaoke::RegisterLanguageListOnce();

  // https://learn.microsoft.com/windows/win32/wer/collecting-user-mode-dumps
  // Kaoke (L2): no DumpFolder. This key is machine-wide, and upstream set it
  // to the installing account's %TEMP%\rime.kaoke (C:\Windows\Temp\rime.kaoke
  // when installed as SYSTEM, a folder any local user can create first), so
  // every user's KaokeServer.exe dumps went to one folder another user could
  // own. Without the value, WER uses its per-user default
  // %LOCALAPPDATA%\CrashDumps. Remove a value left by an earlier install.
  {
    HKEY wer = NULL;
    const REGSAM view = is_wow64() ? KEY_WOW64_64KEY : 0;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, WEASEL_WER_KEY, 0,
                      KEY_SET_VALUE | view, &wer) == ERROR_SUCCESS) {
      RegDeleteValueW(wer, L"DumpFolder");
      RegCloseKey(wer);
    }
  }
  // dump type 0
  SetRegKeyValue(HKEY_LOCAL_MACHINE, WEASEL_WER_KEY, L"DumpType", 0, REG_DWORD,
                 true);
  // CustomDumpFlags, MiniDumpNormal
  SetRegKeyValue(HKEY_LOCAL_MACHINE, WEASEL_WER_KEY, L"CustomDumpFlags", 0,
                 REG_DWORD, true);
  // maximium dump count 10
  SetRegKeyValue(HKEY_LOCAL_MACHINE, WEASEL_WER_KEY, L"DumpCount", 10,
                 REG_DWORD, true);

  // Judge InstallLayoutOrTip by what it does (put the entry in the user's
  // language list), not by its return value (BOOL vs HRESULT is ambiguous).
  // Only a confirmed absence (0) fails the install; if the list cannot be
  // read, or it is not this account's list (-1), carry on.
  if (in_list == 0) {
    MSG_NOT_SILENT_BY_IDS(silent, IDS_STR_ERR_LANGUAGE_LIST,
                          IDS_STR_INSTALL_FAILED, MB_ICONERROR | MB_OK);
    return 1;
  }

  MSG_NOT_SILENT_BY_IDS(silent, IDS_STR_INSTALL_SUCCESS_INFO,
                        IDS_STR_INSTALL_SUCCESS_CAP,
                        MB_ICONINFORMATION | MB_OK);
  return 0;
}

// Kaoke (FIELD-3): delete one of our own keys, `path` under HKLM, in the
// registry view `view`. TRUE if it is gone (or was never there).
static bool delete_own_hklm_key(const std::wstring& path, REGSAM view) {
  HKEY key = NULL;
  LSTATUS st = RegOpenKeyExW(HKEY_LOCAL_MACHINE, path.c_str(), 0,
                             DELETE | KEY_ENUMERATE_SUB_KEYS | KEY_QUERY_VALUE |
                                 KEY_SET_VALUE | view,
                             &key);
  if (st == ERROR_FILE_NOT_FOUND)
    return true;
  if (st != ERROR_SUCCESS)
    return false;
  st = RegDeleteTreeW(key, NULL);  // its values and subkeys
  RegCloseKey(key);
  if (st != ERROR_SUCCESS)
    return false;
  st = RegDeleteKeyExW(HKEY_LOCAL_MACHINE, path.c_str(), view, 0);
  return st == ERROR_SUCCESS || st == ERROR_FILE_NOT_FOUND;
}

// Kaoke (FIELD-3): the fallback when DllUnregisterServer did not run or did
// not finish (e.g. a DLL already gone): delete exactly our CLSID key and our
// TIP key, in the 64- and 32-bit registry views, and nothing else.
static bool remove_text_service_keys() {
  WCHAR clsid[64];
  if (StringFromGUID2(c_clsidTextService, clsid, _countof(clsid)) != 39)
    return false;  // "{xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx}" + NUL
  const std::wstring keys[] = {
      std::wstring(L"SOFTWARE\\Classes\\CLSID\\") + clsid,
      std::wstring(L"SOFTWARE\\Microsoft\\CTF\\TIP\\") + clsid};
  bool ok = true;
  for (const auto& key : keys) {
    ok = delete_own_hklm_key(key, KEY_WOW64_64KEY) && ok;
    ok = delete_own_hklm_key(key, KEY_WOW64_32KEY) && ok;
  }
  return ok;
}

int uninstall(bool silent) {
  // 注销输入法
  int retval = 0;

  // Removes Kaoke from the calling account's language list only; other
  // users' entries point to an unregistered profile after this.
  kaoke::InstallLayoutOrTip(KAOKE_ILOT_UNINSTALL);

  retval += uninstall_ime_file(L".dll", silent, &register_text_service);
  // Always: TSF's own unregistration leaves the TIP key behind, and a failed
  // regsvr32 /u leaves everything.
  if (!remove_text_service_keys())
    retval += 1;

  // 清除注册信息
  RegDeleteKey(HKEY_LOCAL_MACHINE, WEASEL_REG_KEY);
  // RIME_REG_KEY == WEASEL_REG_KEY in Kaoke: no-op, kept for upstream parity
  RegDeleteKey(HKEY_LOCAL_MACHINE, RIME_REG_KEY);

  // delete WER register,
  // "HKEY_LOCAL_MACHINE\\SOFTWARE\\Microsoft\\Windows\\Windows Error
  // Reporting\\LocalDumps\\KaokeServer.exe" no WOW64 redirect

  auto flag_wow64 = is_wow64() ? KEY_WOW64_64KEY : 0;
  RegDeleteKeyEx(HKEY_LOCAL_MACHINE, WEASEL_WER_KEY, flag_wow64, 0);
  if (retval)
    return 1;

  MSG_NOT_SILENT_BY_IDS(silent, IDS_STR_UNINSTALL_SUCCESS_INFO,
                        IDS_STR_UNINSTALL_SUCCESS_CAP,
                        MB_ICONINFORMATION | MB_OK);
  return 0;
}

bool has_installed() {
  WCHAR path[MAX_PATH];
  GetSystemDirectory(path, _countof(path));
  std::wstring sysPath(path);
  DWORD attr = GetFileAttributesW((sysPath + L"\\kaoke.dll").c_str());
  return (attr != INVALID_FILE_ATTRIBUTES &&
          !(attr & FILE_ATTRIBUTE_DIRECTORY));
}
