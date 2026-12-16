#include "stdafx.h"
#include <filesystem>
#include <string>
#include <WeaselUtility.h>

fs::path WeaselUserDataPath() {
  WCHAR _path[MAX_PATH] = {0};
  // Kaoke (L1): RegGetValue with RRF_RT_REG_SZ always NUL-terminates (a
  // value of exactly MAX_PATH characters without NUL fails instead of being
  // read past the end, as RegQueryValueEx allowed).
  DWORD len = sizeof(_path);
  LSTATUS ret = RegGetValueW(HKEY_CURRENT_USER, WEASEL_REG_KEY, L"RimeUserDir",
                             RRF_RT_REG_SZ, NULL, _path, &len);
  if (ret == ERROR_SUCCESS && _path[0]) {
    return fs::path(_path);
  }
  _path[0] = L'\0';
  // default location
  ExpandEnvironmentStringsW(WEASEL_DEFAULT_USER_DIR, _path, _countof(_path));
  return fs::path(_path);
}

fs::path WeaselSharedDataPath() {
  wchar_t _path[MAX_PATH] = {0};
  GetModuleFileNameW(NULL, _path, _countof(_path));
  return fs::path(_path).remove_filename().append("data");
}

std::string GetCustomResource(const char* name, const char* type) {
  const HINSTANCE module = 0;  // main executable
  HRSRC hRes = FindResourceA(module, name, type);
  if (hRes) {
    HGLOBAL hData = LoadResource(module, hRes);
    if (hData) {
      const char* data = (const char*)::LockResource(hData);
      size_t size = ::SizeofResource(module, hRes);

      if (data && size) {
        if (data[size - 1] == '\0')  // null-terminated string
          size--;
        return std::string(data, size);
      }
    }
  }

  return std::string();
}
