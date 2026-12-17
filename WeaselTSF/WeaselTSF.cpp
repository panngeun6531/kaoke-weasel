#include "stdafx.h"

#include <WeaselIPCData.h>
#include <atomic>
#include <thread>
#include <shellapi.h>
#include "WeaselTSF.h"
#include "CandidateList.h"
#include "LanguageBar.h"
#include "Compartment.h"
#include "ResponseParser.h"

static void error_message(const WCHAR* msg) {
  static DWORD next_tick = 0;
  DWORD now = GetTickCount();
  if (now > next_tick) {
    next_tick = now + 10000;  // (ms)
    MessageBox(NULL, msg, get_weasel_ime_name().c_str(), MB_ICONERROR | MB_OK);
  }
}

WeaselTSF::WeaselTSF() {
  _cRef = 1;

  _dwThreadMgrEventSinkCookie = TF_INVALID_COOKIE;

  _dwTextEditSinkCookie = TF_INVALID_COOKIE;
  _dwTextLayoutSinkCookie = TF_INVALID_COOKIE;
  _dwThreadFocusSinkCookie = TF_INVALID_COOKIE;
  _fTestKeyDownPending = FALSE;
  _fTestKeyUpPending = FALSE;

  _fCUASWorkaroundTested = _fCUASWorkaroundEnabled = FALSE;

  _cand = new CCandidateList(this);

  DllAddRef();
}

WeaselTSF::~WeaselTSF() {
  DllRelease();
}

STDAPI WeaselTSF::QueryInterface(REFIID riid, void** ppvObject) {
  if (ppvObject == NULL)
    return E_INVALIDARG;

  *ppvObject = NULL;

  if (IsEqualIID(riid, IID_IUnknown) ||
      IsEqualIID(riid, IID_ITfTextInputProcessor))
    *ppvObject = (ITfTextInputProcessor*)this;
  else if (IsEqualIID(riid, IID_ITfTextInputProcessorEx))
    *ppvObject = (ITfTextInputProcessorEx*)this;
  else if (IsEqualIID(riid, IID_ITfThreadMgrEventSink))
    *ppvObject = (ITfThreadMgrEventSink*)this;
  else if (IsEqualIID(riid, IID_ITfTextEditSink))
    *ppvObject = (ITfTextEditSink*)this;
  else if (IsEqualIID(riid, IID_ITfTextLayoutSink))
    *ppvObject = (ITfTextLayoutSink*)this;
  else if (IsEqualIID(riid, IID_ITfKeyEventSink))
    *ppvObject = (ITfKeyEventSink*)this;
  else if (IsEqualIID(riid, IID_ITfCompositionSink))
    *ppvObject = (ITfCompositionSink*)this;
  else if (IsEqualIID(riid, IID_ITfEditSession))
    *ppvObject = (ITfEditSession*)this;
  else if (IsEqualIID(riid, IID_ITfThreadFocusSink))
    *ppvObject = (ITfThreadFocusSink*)this;
  else if (IsEqualIID(riid, IID_ITfDisplayAttributeProvider))
    *ppvObject = (ITfDisplayAttributeProvider*)this;

  if (*ppvObject) {
    AddRef();
    return S_OK;
  }
  return E_NOINTERFACE;
}

STDAPI_(ULONG) WeaselTSF::AddRef() {
  return ++_cRef;
}

STDAPI_(ULONG) WeaselTSF::Release() {
  LONG cr = --_cRef;

  assert(_cRef >= 0);

  if (_cRef == 0)
    delete this;

  return cr;
}

STDAPI WeaselTSF::Activate(ITfThreadMgr* pThreadMgr, TfClientId tfClientId) {
  return ActivateEx(pThreadMgr, tfClientId, 0U);
}

STDAPI WeaselTSF::Deactivate() try {
  m_client.EndSession();

  _InitTextEditSink(com_ptr<ITfDocumentMgr>());

  _UninitThreadMgrEventSink();

  _UninitKeyEventSink();
  _UninitPreservedKey();

  _UninitLanguageBar();

  _UninitCompartment();

  _UninitThreadMgrEventSink();

  _pThreadMgr = NULL;

  _tfClientId = TF_CLIENTID_NULL;

  _cand->DestroyAll();

  return S_OK;
} catch (...) {
  return S_OK;
}

STDAPI WeaselTSF::ActivateEx(ITfThreadMgr* pThreadMgr,
                             TfClientId tfClientId,
                             DWORD dwFlags) try {
  com_ptr<ITfDocumentMgr> pDocMgrFocus;
  _activateFlags = dwFlags;

  _pThreadMgr = pThreadMgr;
  _tfClientId = tfClientId;

  if (!_InitThreadMgrEventSink())
    goto ExitError;

  if ((_pThreadMgr->GetFocus(&pDocMgrFocus) == S_OK) &&
      (pDocMgrFocus != NULL)) {
    _InitTextEditSink(pDocMgrFocus);
  }

  if (!_InitKeyEventSink())
    goto ExitError;

  // if (!_InitDisplayAttributeGuidAtom())
  //	goto ExitError;
  //	some app might init failed because it not provide DisplayAttributeInfo,
  // like some opengl stuff
  _InitDisplayAttributeGuidAtom();

  if (!_InitPreservedKey())
    goto ExitError;

  if (!_InitLanguageBar())
    goto ExitError;

  if (!_IsKeyboardOpen())
    _SetKeyboardOpen(TRUE);

  if (!_InitCompartment())
    goto ExitError;
  if (!_InitThreadFocusSink())
    goto ExitError;

  _EnsureServerConnected();

  return S_OK;

ExitError:
  Deactivate();
  return E_FAIL;
} catch (...) {
  Deactivate();
  return E_FAIL;
}

STDMETHODIMP WeaselTSF::OnSetThreadFocus() try {
  std::wstring _ToggleImeOnOpenClose{};
  RegGetStringValue(HKEY_CURRENT_USER, WEASEL_REG_KEY,
                    L"ToggleImeOnOpenClose", _ToggleImeOnOpenClose);
  _isToOpenClose = (_ToggleImeOnOpenClose == L"yes");
  if (m_client.Echo()) {
    m_client.ProcessKeyEvent(0);
    weasel::ResponseParser parser(NULL, NULL, &_status, NULL, &_cand->style());
    bool ok = m_client.GetResponseData(std::ref(parser));
    if (ok)
      _UpdateLanguageBar(_status);
  }
  return S_OK;
} catch (...) {
  return S_OK;
}
STDMETHODIMP WeaselTSF::OnKillThreadFocus() try {
  _AbortComposition();
  return S_OK;
} catch (...) {
  return S_OK;
}
BOOL WeaselTSF::_InitThreadFocusSink() {
  com_ptr<ITfSource> pSource;
  if (FAILED(_pThreadMgr->QueryInterface(&pSource)))
    return FALSE;
  if (FAILED(pSource->AdviseSink(IID_ITfThreadFocusSink,
                                 (ITfThreadFocusSink*)this,
                                 &_dwThreadFocusSinkCookie)))
    return FALSE;
  return TRUE;
}
void WeaselTSF::_UninitThreadFocusSink() {
  com_ptr<ITfSource> pSource;
  if (FAILED(_pThreadMgr->QueryInterface(&pSource)))
    return;
  if (FAILED(pSource->UnadviseSink(_dwThreadFocusSinkCookie)))
    return;
}

STDMETHODIMP WeaselTSF::OnActivated(REFCLSID clsid,
                                    REFGUID guidProfile,
                                    BOOL isActivated) try {
  if (!IsEqualCLSID(clsid, c_clsidTextService)) {
    return S_OK;
  }

  if (isActivated) {
    _ShowLanguageBar(TRUE);
    _UpdateLanguageBar(_status);
  } else {
    _DeleteCandidateList();
    _ShowLanguageBar(FALSE);
  }
  return S_OK;
} catch (...) {
  return S_OK;
}

void WeaselTSF::_Reconnect() {
  m_client.Disconnect();
  m_client.Connect(NULL);
  m_client.StartSession();
  weasel::ResponseParser parser(NULL, NULL, &_status, NULL, &_cand->style());
  bool ok = m_client.GetResponseData(std::ref(parser));
  if (ok) {
    _UpdateLanguageBar(_status);
  }
}

namespace {
// What a launch thread starts, in `dir`.
struct ServerLaunch {
  std::wstring dir;
  // false: start_service.bat (a plain start); true: KaokeServer.exe /restart.
  bool restart = false;
};

// Kaoke (FIELD-4): the GetTickCount64() of this process's last automatic
// start_service.bat launch (0: none yet), and the least time between two.
std::atomic<ULONGLONG> g_last_auto_launch{0};
constexpr ULONGLONG kAutoLaunchIntervalMs = 10000;
}  // namespace

static DWORD WINAPI StartServiceThread(LPVOID param) {
  ServerLaunch* launch = static_cast<ServerLaunch*>(param);
  try {
    if (launch->restart)
      ShellExecuteW(NULL, L"open",
                    (launch->dir + L"\\KaokeServer.exe").c_str(), L"/restart",
                    launch->dir.c_str(), SW_HIDE);
    else
      ShellExecuteW(NULL, L"open",
                    (launch->dir + L"\\start_service.bat").c_str(), NULL,
                    launch->dir.c_str(), SW_HIDE);
  } catch (...) {
  }
  delete launch;
  // Drops the reference LaunchServerAsyncImpl took, after leaving our code.
  ::FreeLibraryAndExitThread(g_hInst, 0);
  return 0;
}

static void LaunchServerAsyncImpl(const std::wstring& dir,
                                  bool restart) noexcept {
  ServerLaunch* arg = nullptr;
  try {
    arg = new ServerLaunch{dir, restart};
  } catch (...) {
    return;
  }
  HMODULE self = NULL;
  if (!::GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                            reinterpret_cast<LPCWSTR>(&StartServiceThread),
                            &self)) {
    delete arg;
    return;
  }
  HANDLE thread = ::CreateThread(NULL, 0, StartServiceThread, arg, 0, NULL);
  if (thread == NULL) {
    ::FreeLibrary(self);
    delete arg;
    return;
  }
  ::CloseHandle(thread);  // nothing waits for it
}

void LaunchStartServiceAsync(const std::wstring& dir) noexcept {
  if (dir.empty())
    return;
  // Kaoke (T7): a server started from an AppContainer or low-integrity app
  // would run sandboxed too, and KaokeServer.exe refuses to serve there.
  // Such apps rely on a server started at Medium (at sign-in, or by any
  // desktop app that uses Kaoke).
  if (weasel::CurrentProcessSandboxState() != 0)
    return;
  try {
    // Kaoke (FIELD-4): a server that is starting, initializing RIME or
    // serving holds its single-instance mutex. Then start nothing: the
    // next key press connects again (and its keys pass through to the app
    // meanwhile). Upstream started another server here, which shut the
    // running one down, and the apps' launches kept every server from
    // finishing its start after sign-in.
    if (weasel::ServerInstanceExists())
      return;
  } catch (...) {
    return;
  }
  // At most one launch per kAutoLaunchIntervalMs in this process, however
  // many keys fail meanwhile (a new server needs a moment to take the
  // mutex).
  const ULONGLONG now = ::GetTickCount64();
  ULONGLONG last = g_last_auto_launch.load();
  if (last != 0 && now - last < kAutoLaunchIntervalMs)
    return;
  if (!g_last_auto_launch.compare_exchange_strong(last, now))
    return;  // another thread of this process launched just now
  LaunchServerAsyncImpl(dir, false);
}

void RestartServerAsync(const std::wstring& dir) noexcept {
  if (dir.empty())
    return;
  // Kaoke (T7): as above, never from a sandboxed app.
  if (weasel::CurrentProcessSandboxState() != 0)
    return;
  // The user asked for it: no back-off, and it replaces a running server
  // (FIELD-4: a plain start no longer does).
  LaunchServerAsyncImpl(dir, true);
}

static unsigned int retry = 0;

bool WeaselTSF::_EnsureServerConnected() {
  if (!m_client.Echo()) {
    _Reconnect();
    retry++;
    if (retry >= 6) {
      HANDLE hMutex = CreateMutex(NULL, TRUE, L"KaokeTypingDeployerExclusiveMutex");
      // Read right away: Echo() below changes the last error.
      const bool deployer_running = ::GetLastError() == ERROR_ALREADY_EXISTS;
      if (hMutex) {
        CloseHandle(hMutex);
      }
      // Kaoke (FIELD-2): upstream's worker thread called _Reconnect() on
      // `this` 500 ms later, i.e. closed and replaced m_client's pipe handle
      // while this thread might be using it, and touched `this` after the
      // TSF could have released it. Only the TSF thread touches m_client:
      // the next key press reconnects here. Kaoke (FIELD-4): the launch
      // starts nothing while a server holds its single-instance mutex
      // (starting, initializing or serving) and at most once per 10 s in
      // this process; a server it starts exits if another already runs.
      if (!deployer_running && !m_client.Echo())
        LaunchStartServiceAsync(_GetRootDir());
      retry = 0;
    }
    return (m_client.Echo() != 0);
  } else {
    return true;
  }
}
