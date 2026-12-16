#include "stdafx.h"
#include "Register.h"
#include <strsafe.h>
#include <vector>
#include <WeaselUtility.h>

#define CLSID_STRLEN 38  // strlen("{xxxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxx}")

static const char c_szInfoKeyPrefix[] = "CLSID\\";
// Kaoke (FIELD-3): upstream had "Software\\Microsft\\..." (sic) under
// HKEY_CLASSES_ROOT, so UnregisterServer never deleted the TIP key and an
// uninstall left HKLM\SOFTWARE\Microsoft\CTF\TIP\{CLSID} behind.
static const char c_szTipKeyPrefix[] = "SOFTWARE\\Microsoft\\CTF\\TIP\\";
static const char c_szInProcSvr32[] = "InprocServer32";
static const char c_szModelName[] = "ThreadingModel";

// FIELD-1: the keyboard layout under the Kaoke profile. Without a substitute
// layout the TIP runs over the Lao language's default layout (00000454, Lao
// letters on the letter keys): keys RIME does not eat (ascii mode, English
// passthrough) were typed as Lao letters by the app. US (KLID 00000409, HKL
// 0x04090409 on every system) is what romanised Lao is typed on.
static const HKL kUsLayout = reinterpret_cast<HKL>(static_cast<ULONG_PTR>(0x04090409));

// The US HKL, loaded in this process if it was not loaded yet (in case TSF
// checks that a substitute HKL is a loaded layout). *loaded_here says whether
// this call loaded it, so the caller can unload it again.
static HKL LoadUsLayout(bool* loaded_here) {
  *loaded_here = false;
  int n = ::GetKeyboardLayoutList(0, NULL);
  if (n > 0) {
    std::vector<HKL> layouts(n);
    n = ::GetKeyboardLayoutList(n, layouts.data());
    for (int i = 0; i < n; ++i)
      if (layouts[i] == kUsLayout)
        return kUsLayout;
  }
  HKL hkl = ::LoadKeyboardLayoutW(L"00000409", KLF_NOTELLSHELL);
  if (hkl == NULL)
    return kUsLayout;  // the value is fixed; TSF loads it on activation
  *loaded_here = (hkl == kUsLayout);
  return hkl;
}

// Registration is silent (regsvr32 /s); failures that do not stop it are
// reported to a debugger (e.g. Sysinternals DebugView).
static void LogRegistration(const wchar_t* what, HRESULT hr) {
  wchar_t line[256];
  if (SUCCEEDED(StringCchPrintfW(line, ARRAYSIZE(line),
                                 L"Kaoke TSF registration: %s (hr=0x%08lX)\n",
                                 what, static_cast<unsigned long>(hr))))
    ::OutputDebugStringW(line);
}

BOOL RegisterProfiles() {
#define CHECK_HR(hr) \
  if (FAILED(hr))    \
  return FALSE

  CComPtr<ITfInputProcessorProfileMgr> pInputProcessorProfileMgr;
  CHECK_HR(pInputProcessorProfileMgr.CoCreateInstance(
      CLSID_TF_InputProcessorProfiles, NULL, CLSCTX_ALL));
  const auto text_service_desc = get_weasel_ime_name();
  const WCHAR* text_service_desc_str = text_service_desc.c_str();
  ULONG text_service_desc_len = text_service_desc.size() * sizeof(wchar_t);

  WCHAR achIconFile[MAX_PATH];
  ULONG cchIconFile =
      GetModuleFileNameW(g_hInst, achIconFile, ARRAYSIZE(achIconFile));

  const auto register_profile = [&](LANGID langId, HKL hkl, BOOL enable) {
    return pInputProcessorProfileMgr->RegisterProfile(
        c_clsidTextService, langId, c_guidProfile, text_service_desc_str,
        text_service_desc_len, achIconFile, cchIconFile, TEXTSERVICE_ICON_INDEX,
        hkl, 0, enable, 0);
  };

  // One Lao profile, TSF only (no legacy IMM32 .ime), with the US keyboard
  // layout as its substitute (FIELD-1). RegisterProfile stores hklSubstitute.
  // The substitute must never cost the IME itself: a failure here makes
  // DllRegisterServer unregister the whole text service. So if
  // RegisterProfile refuses the substitute, register once more without it
  // (ConvertKeyEvent still gives RIME ASCII; only passthrough keys then
  // follow the Lao layout), and SubstituteKeyboardLayout, which sets the
  // same value again for a profile registered by an older build, is best
  // effort.
  bool loaded_here = false;
  HKL us = LoadUsLayout(&loaded_here);
  HRESULT hr = register_profile(TEXTSERVICE_LANGID, us, TRUE);
  if (FAILED(hr)) {
    LogRegistration(L"RegisterProfile with the US substitute layout failed; "
                    L"registering without it",
                    hr);
    hr = register_profile(TEXTSERVICE_LANGID, NULL, TRUE);
    if (FAILED(hr))
      LogRegistration(L"RegisterProfile without a substitute failed too", hr);
  } else {
    CComPtr<ITfInputProcessorProfiles> pInputProcessorProfiles;
    HRESULT sub = pInputProcessorProfiles.CoCreateInstance(
        CLSID_TF_InputProcessorProfiles, NULL, CLSCTX_ALL);
    if (SUCCEEDED(sub))
      sub = pInputProcessorProfiles->SubstituteKeyboardLayout(
          c_clsidTextService, TEXTSERVICE_LANGID, c_guidProfile, us);
    if (FAILED(sub))
      LogRegistration(L"SubstituteKeyboardLayout failed (ignored; "
                      L"RegisterProfile already stored the substitute)",
                      sub);
  }
  if (loaded_here)
    ::UnloadKeyboardLayout(us);
  CHECK_HR(hr);
#undef CHECK_HR

  return TRUE;
}

void UnregisterProfiles() {
  CComPtr<ITfInputProcessorProfileMgr> pInputProcessorProfileMgr;
  if (FAILED(pInputProcessorProfileMgr.CoCreateInstance(
          CLSID_TF_InputProcessorProfiles, NULL, CLSCTX_ALL)))
    return;
  // Symmetric with RegisterProfiles: drop the substitute layout, then the
  // profile (UnregisterProfile removes the whole profile entry anyway).
  CComPtr<ITfInputProcessorProfiles> pInputProcessorProfiles;
  if (SUCCEEDED(pInputProcessorProfiles.CoCreateInstance(
          CLSID_TF_InputProcessorProfiles, NULL, CLSCTX_ALL)))
    pInputProcessorProfiles->SubstituteKeyboardLayout(
        c_clsidTextService, TEXTSERVICE_LANGID, c_guidProfile, NULL);
  const auto unregister_profile = [&](LANGID id) {
    pInputProcessorProfileMgr->UnregisterProfile(c_clsidTextService, id,
                                                 c_guidProfile, 0);
  };
  unregister_profile(TEXTSERVICE_LANGID);
}

const GUID SupportCategories0[] = {
    GUID_TFCAT_CATEGORY_OF_TIP, GUID_TFCAT_TIP_KEYBOARD,
    // GUID_TFCAT_TIP_SPEECH,
    // GUID_TFCAT_TIP_HANDWRITING,
    GUID_TFCAT_TIPCAP_SECUREMODE, GUID_TFCAT_TIPCAP_UIELEMENTENABLED,
    GUID_TFCAT_TIPCAP_INPUTMODECOMPARTMENT, GUID_TFCAT_TIPCAP_COMLESS,
    GUID_TFCAT_TIPCAP_WOW16, GUID_TFCAT_TIPCAP_IMMERSIVESUPPORT,
    GUID_TFCAT_TIPCAP_SYSTRAYSUPPORT, GUID_TFCAT_PROP_AUDIODATA,
    GUID_TFCAT_PROP_INKDATA, GUID_TFCAT_PROPSTYLE_CUSTOM,
    GUID_TFCAT_PROPSTYLE_STATIC, GUID_TFCAT_PROPSTYLE_STATICCOMPACT,
    GUID_TFCAT_DISPLAYATTRIBUTEPROVIDER, GUID_TFCAT_DISPLAYATTRIBUTEPROPERTY};

BOOL RegisterCategories() {
  CComPtr<ITfCategoryMgr> pCategoryMgr = NULL;
  if (FAILED(CoCreateInstance(CLSID_TF_CategoryMgr, NULL, CLSCTX_INPROC_SERVER,
                              IID_ITfCategoryMgr, (LPVOID*)&pCategoryMgr)))
    return FALSE;
  for (const auto& guid : SupportCategories0) {
    if (FAILED(pCategoryMgr->RegisterCategory(c_clsidTextService, guid,
                                              c_clsidTextService)))
      return FALSE;
  }
  return TRUE;
}

void UnregisterCategories() {
  CComPtr<ITfCategoryMgr> pCategoryMgr = NULL;
  if (FAILED(CoCreateInstance(CLSID_TF_CategoryMgr, NULL, CLSCTX_INPROC_SERVER,
                              IID_ITfCategoryMgr, (LPVOID*)&pCategoryMgr)))
    return;
  for (const auto& guid : SupportCategories0)
    pCategoryMgr->UnregisterCategory(c_clsidTextService, guid,
                                     c_clsidTextService);
}

static BOOL CLSIDToStringA(REFGUID refGUID, char* pchA) {
  static const BYTE GuidMap[] = {3,   2, 1, 0,   '-', 5,  4,  '-', 7,  6,
                                 '-', 8, 9, '-', 10,  11, 12, 13,  14, 15};

  static const char szDigits[] = "0123456789ABCDEF";

  int i;
  char* p = pchA;

  const BYTE* pBytes = (const BYTE*)&refGUID;

  *p++ = '{';
  for (i = 0; i < sizeof(GuidMap); i++) {
    if (GuidMap[i] == '-')
      *p++ = '-';
    else {
      *p++ = szDigits[(pBytes[GuidMap[i]] & 0xF0) >> 4];
      *p++ = szDigits[(pBytes[GuidMap[i]] & 0x0F)];
    }
  }
  *p++ = '}';
  *p = '\0';
  return TRUE;
}

static LONG RecurseDeleteKeyA(HKEY hParentKey, LPCSTR lpszKey) {
  HKEY hKey;
  LONG lRes;
  FILETIME time;
  CHAR szBuffer[256];
  DWORD dwSize = ARRAYSIZE(szBuffer);

  if (RegOpenKeyA(hParentKey, lpszKey, &hKey) != ERROR_SUCCESS)
    return ERROR_SUCCESS;

  lRes = ERROR_SUCCESS;
  while (RegEnumKeyExA(hKey, 0, szBuffer, &dwSize, NULL, NULL, NULL, &time) ==
         ERROR_SUCCESS) {
    szBuffer[ARRAYSIZE(szBuffer) - 1] = '\0';
    lRes = RecurseDeleteKeyA(hKey, szBuffer);
    if (lRes != ERROR_SUCCESS)
      break;
    dwSize = ARRAYSIZE(szBuffer);
  }
  RegCloseKey(hKey);

  return lRes == ERROR_SUCCESS ? RegDeleteKeyA(hParentKey, lpszKey) : lRes;
}

BOOL RegisterServer() {
  DWORD dw;
  HKEY hKey;
  HKEY hSubKey;
  BOOL fRet;
  char achIMEKey[ARRAYSIZE(c_szInfoKeyPrefix) + CLSID_STRLEN];
  char achFileName[MAX_PATH];

  if (!CLSIDToStringA(c_clsidTextService,
                      achIMEKey + ARRAYSIZE(c_szInfoKeyPrefix) - 1))
    return FALSE;
  memcpy(achIMEKey, c_szInfoKeyPrefix, sizeof(c_szInfoKeyPrefix) - 1);

  if (fRet = RegCreateKeyExA(HKEY_CLASSES_ROOT, achIMEKey, 0, NULL,
                             REG_OPTION_NON_VOLATILE, KEY_WRITE, NULL, &hKey,
                             &dw) == ERROR_SUCCESS) {
    fRet &= RegSetValueExA(hKey, NULL, 0, REG_SZ, (BYTE*)TEXTSERVICE_DESC_A,
                           sizeof TEXTSERVICE_DESC_A) == ERROR_SUCCESS;
    if (fRet &=
        RegCreateKeyExA(hKey, c_szInProcSvr32, 0, NULL, REG_OPTION_NON_VOLATILE,
                        KEY_WRITE, NULL, &hSubKey, &dw) == ERROR_SUCCESS) {
      dw = GetModuleFileNameA(g_hInst, achFileName, ARRAYSIZE(achFileName));

#ifdef _M_ARM64
      {
        // On ARM64 we use ARM64X redirection DLL.
        // When loaded, kaoke.dll will be redirected to kaokeARM64.dll on
        // ARM64 processes, and kaokex64.dll on x64 processes.
        //
        // But GetModuleFileNameA will return the actual loaded DLL name aka
        // kaokeARM64.dll Rewrite the path to point to the redirector.

        char wrapperPath[MAX_PATH];
        StringCbCatA(achFileName, MAX_PATH, "\\..\\kaoke.dll");
        GetFullPathNameA(achFileName, MAX_PATH, wrapperPath, NULL);
        memcpy(achFileName, wrapperPath, MAX_PATH);
      }
#endif

      fRet &= RegSetValueExA(hSubKey, NULL, 0, REG_SZ, (BYTE*)achFileName,
                             (strlen(achFileName) + 1) * sizeof(char)) ==
              ERROR_SUCCESS;
      fRet &= RegSetValueExA(hSubKey, c_szModelName, 0, REG_SZ,
                             (BYTE*)TEXTSERVICE_MODEL,
                             sizeof TEXTSERVICE_MODEL) == ERROR_SUCCESS;
      RegCloseKey(hSubKey);
    }
    RegCloseKey(hKey);
  }
  return fRet;
}

BOOL UnregisterServer() {
  char achIMEKey[ARRAYSIZE(c_szInfoKeyPrefix) + CLSID_STRLEN];
  if (!CLSIDToStringA(c_clsidTextService,
                      achIMEKey + ARRAYSIZE(c_szInfoKeyPrefix) - 1))
    return FALSE;
  memcpy(achIMEKey, c_szInfoKeyPrefix, sizeof(c_szInfoKeyPrefix) - 1);
  BOOL ok = RecurseDeleteKeyA(HKEY_CLASSES_ROOT, achIMEKey) == ERROR_SUCCESS;

  // TSF's UnregisterProfile/UnregisterCategory leave the TIP key and its
  // empty subkeys behind, so delete HKLM\...\CTF\TIP\{CLSID} itself (one
  // key shared by the 32- and 64-bit registry views). Our CLSID only.
  char tipKey[ARRAYSIZE(c_szTipKeyPrefix) + CLSID_STRLEN];
  if (!CLSIDToStringA(c_clsidTextService,
                      tipKey + ARRAYSIZE(c_szTipKeyPrefix) - 1))
    return FALSE;
  memcpy(tipKey, c_szTipKeyPrefix, sizeof(c_szTipKeyPrefix) - 1);
  ok &= RecurseDeleteKeyA(HKEY_LOCAL_MACHINE, tipKey) == ERROR_SUCCESS;
  return ok;
}
