#include "stdafx.h"
#include "WeaselServerImpl.h"
#include <mutex>
#include <vector>
#include <Windows.h>
#include <resource.h>
#include <WeaselUtility.h>
#include <KaokeServerLog.h>

namespace weasel {
class PipeServer : public PipeChannel<DWORD, PipeMessage> {
 public:
  /* Handles one request of `conn` and returns the reply code; the reply
     body goes into `conn`. */
  using ServerHandler =
      std::function<DWORD(PipeConnection& conn, PipeMessage const& msg)>;
  /* Called once when a connection has gone away. */
  using DisconnectHandler = std::function<void(PipeConnection& conn)>;

  PipeServer(std::wstring&& pn_cmd, SECURITY_ATTRIBUTES* s);

 public:
  /* Kaoke: create the first pipe instance with FILE_FLAG_FIRST_PIPE_INSTANCE.
     False if that fails (ERROR_ACCESS_DENIED: another process already holds
     the name); the server must then not serve. Call once, before Listen. */
  bool CreateFirstInstance();
  /* Returns only if the server must stop (see _NextInstance). */
  void Listen(ServerHandler const& handler,
              DisconnectHandler const& on_disconnect);

 private:
  /* Kaoke (M1): each connection reads its requests into, and writes its
     replies from, its own buffers. Only `handler` runs under the server's
     API lock; ReadFile and WriteFile do not, so a client that stops reading
     cannot block the others. */
  void _ProcessPipeThread(HANDLE pipe,
                          ULONGLONG id,
                          ServerHandler const& handler,
                          DisconnectHandler const& on_disconnect);
  /* Reply = the DWORD code, then (if the handler wrote one) the body padded
     with zeros to the whole buffer, as the client expects. Returns the
     number of bytes to write. */
  size_t _BuildReply(char* reply, DWORD result, PipeConnection const& conn);
  /* Kaoke (M2): true only if the client of `pipe` is Medium integrity or
     higher and not an AppContainer. Call after a message has been read
     (impersonation needs that). False if its token cannot be read. */
  static bool _ClientMayControl(HANDLE pipe);
  /* Kaoke (M3): the pipe's owner SID and DACL as they were when this server
     took the name (all instances share one descriptor). */
  bool _RememberSecurity(HANDLE pipe);
  /* True only if the pipe's owner and DACL are still exactly those. */
  bool _SecurityUnchanged(HANDLE pipe) const;
  /* Kaoke (M3, Pass B review concern 1): same-user code can rewrite the DACL
     (the owner has WRITE_DAC), e.g. to let another account add instances or
     to take away this user's FILE_CREATE_PIPE_INSTANCE. If the DACL of
     `pipe` (an instance of this server's own pipe) changed, set the saved
     one again through `pipe` (instances are opened with WRITE_DAC, so a
     later DACL cannot take that away), log it and go on. A changed owner is
     not restored (FIELD-4: instances cannot have WRITE_OWNER; only elevated
     code or an administrator can make another SID the owner): the server
     stops. False if the server must stop. */
  bool _KeepSecurity(HANDLE pipe);
  static bool _ReadSecurity(HANDLE pipe,
                            std::vector<BYTE>& owner,
                            std::vector<BYTE>& dacl);
  /* Create the next (not first) instance into `listening`. `held` is an
     instance of this server's pipe that it still holds (the one just
     connected), or INVALID_HANDLE_VALUE after a transient error. While one is
     held the name cannot have changed hands, so a changed owner or DACL is
     restored first (through `held`) and the new instance is ours; with none
     held, a new instance whose owner or DACL differ may be someone else's
     pipe and is never "restored". False if the server must stop; true
     otherwise, with `listening` still invalid after a transient error. */
  bool _NextInstance(HANDLE held);
  static void _Log(const wchar_t* what, DWORD err);

  /* The instance waiting for the next client. */
  HANDLE listening = INVALID_HANDLE_VALUE;
  /* The last connection id given out (only Listen's thread uses it). */
  ULONGLONG last_connection = 0;
  /* See _RememberSecurity. */
  std::vector<BYTE> owner_at_start;
  std::vector<BYTE> dacl_at_start;
};
}  // namespace weasel

using namespace weasel;

extern CAppModule _Module;

ServerImpl::ServerImpl()
    : channel(std::make_unique<PipeServer>(GetPipeName(), sa.get_attr())),
      m_pRequestHandler(NULL),
      m_darkMode(IsUserDarkMode()) {
  m_hUser32Module = GetModuleHandle(_T("user32.dll"));
}

ServerImpl::~ServerImpl() {
  _Finailize();
}

void ServerImpl::_Finailize() {
  if (pipeThread != nullptr) {
    pipeThread->interrupt();
    pipeThread = nullptr;
  } else {
    // avoid finalize again
    return;
  }

  if (IsWindow()) {
    DestroyWindow();
  }
}

LRESULT ServerImpl::OnColorChange(UINT uMsg,
                                  WPARAM wParam,
                                  LPARAM lParam,
                                  BOOL& bHandled) {
  if (IsUserDarkMode() != m_darkMode) {
    m_darkMode = IsUserDarkMode();
    m_pRequestHandler->UpdateColorTheme(m_darkMode);
  }
  return 0;
}

LRESULT ServerImpl::OnCreate(UINT uMsg,
                             WPARAM wParam,
                             LPARAM lParam,
                             BOOL& bHandled) {
  // not neccessary...
  ::SetWindowText(m_hWnd, WEASEL_IPC_WINDOW);
  return 0;
}

LRESULT ServerImpl::OnClose(UINT uMsg,
                            WPARAM wParam,
                            LPARAM lParam,
                            BOOL& bHandled) {
  kaoke::ServerLogInfo(L"WM_CLOSE received; stopping.");
  Stop();
  return 0;
}

LRESULT ServerImpl::OnDestroy(UINT uMsg,
                              WPARAM wParam,
                              LPARAM lParam,
                              BOOL& bHandled) {
  bHandled = FALSE;
  return 1;
}

LRESULT ServerImpl::OnQueryEndSystemSession(UINT uMsg,
                                            WPARAM wParam,
                                            LPARAM lParam,
                                            BOOL& bHandled) {
  return TRUE;
}

LRESULT ServerImpl::OnEndSystemSession(UINT uMsg,
                                       WPARAM wParam,
                                       LPARAM lParam,
                                       BOOL& bHandled) {
  if (wParam)
    kaoke::ServerLogInfo(L"the Windows session is ending.");
  if (m_pRequestHandler) {
    m_pRequestHandler->Finalize();
    m_pRequestHandler = nullptr;
  }
  return 0;
}

LRESULT ServerImpl::OnCommand(UINT uMsg,
                              WPARAM wParam,
                              LPARAM lParam,
                              BOOL& bHandled) {
  UINT uID = LOWORD(wParam);
  switch (uID) {
    case ID_WEASELTRAY_ENABLE_ASCII:
      m_pRequestHandler->SetOption(lParam, "ascii_mode", true);
      return 0;
    case ID_WEASELTRAY_DISABLE_ASCII:
      m_pRequestHandler->SetOption(lParam, "ascii_mode", false);
      return 0;
    default:;
  }

  std::map<UINT, CommandHandler>::iterator it = m_MenuHandlers.find(uID);
  if (it == m_MenuHandlers.end()) {
    bHandled = FALSE;
    return 0;
  }
  it->second();  // execute command
  return 0;
}

DWORD ServerImpl::OnCommand(WEASEL_IPC_COMMAND uMsg,
                            DWORD wParam,
                            DWORD lParam) {
  BOOL handled = TRUE;
  OnCommand(uMsg, wParam, lParam, handled);
  return handled;
}

int ServerImpl::Start() {
  // Kaoke (FIELD-4): the single-instance mutex
  // (weasel::ServerInstanceMutexName) is taken in WeaselServer.cpp before
  // any heavy work and held for the whole process, so this process is the
  // only server of this user in this session by now.

  // Kaoke: own the pipe name before anything else. If another process
  // already holds it (another account squatting it, for example), do not
  // serve at all: no retry, and the IME clients refuse that pipe anyway.
  if (!channel->CreateFirstInstance()) {
    return 0;
  }

  HWND hwnd = Create(NULL);

  return (int)hwnd;
}

int ServerImpl::Stop() {
  // DO NOT exit process or finalize here
  // Let WeaselServer handle this
  PostMessage(WM_QUIT);
  return 0;
}

static std::mutex g_api_mutex;

int ServerImpl::Run() {
  // Kaoke (M1): only the handler runs under g_api_mutex. Each connection
  // thread reads its request and writes its reply in its own buffers, so no
  // client can see or overwrite another client's request or reply.
  m_listener = [this](PipeConnection& conn, PipeMessage const& msg) -> DWORD {
    std::lock_guard guard(g_api_mutex);
    return HandlePipeMessage(conn, msg);
  };
  m_on_disconnect = [this](PipeConnection& conn) {
    std::lock_guard guard(g_api_mutex);
    _DropConnection(conn);
  };
  pipeThread = std::make_unique<boost::thread>([this]() {
    channel->Listen(m_listener, m_on_disconnect);
    // Kaoke: Listen returns only when the pipe can no longer be served
    // safely; quit instead of running without (or with someone else's) pipe.
    kaoke::ServerLogWarning(
        L"the IPC pipe can no longer be served (see the line before); "
        L"stopping.");
    Stop();
  });

  CMessageLoop theLoop;
  _Module.AddMessageLoop(&theLoop);
  int nRet = theLoop.Run();
  _Module.RemoveMessageLoop();
  return nRet;
}

// Kaoke (H1): only reached for a session of the asking connection (see
// _Allowed), so ECHO tells nothing about other connections' sessions.
DWORD ServerImpl::OnEcho(WEASEL_IPC_COMMAND uMsg, DWORD wParam, DWORD lParam) {
  if (!m_pRequestHandler)
    return 0;
  return m_pRequestHandler->FindSession(lParam);
}

DWORD ServerImpl::OnStartSession(WEASEL_IPC_COMMAND uMsg,
                                 DWORD wParam,
                                 DWORD lParam) {
  if (!m_pRequestHandler || !m_conn || !m_conn->body)
    return 0;
  // Kaoke (H1): forget this connection's sessions that no longer exist
  // (ended by maintenance, for example), then refuse a connection that
  // already holds kMaxSessionsPerConnection live sessions.
  size_t live = 0;
  for (auto it = m_session_owner.begin(); it != m_session_owner.end();) {
    if (it->second == m_conn->id &&
        m_pRequestHandler->FindSession(it->first) != it->first) {
      it = m_session_owner.erase(it);
      continue;
    }
    if (it->second == m_conn->id)
      ++live;
    ++it;
  }
  if (live >= kMaxSessionsPerConnection)
    return 0;
  // The body of this connection's request (M1), not a shared buffer. It is
  // zero padded and longer than the WEASEL_IPC_BUFFER_LENGTH characters that
  // _ReadClientInfo reads at most.
  const DWORD ipc_id = m_pRequestHandler->AddSession(
      const_cast<LPWSTR>(m_conn->body), _ReplyWriter());
  // The new session belongs to this connection only. An id that an earlier
  // connection still listed (its session is gone) now belongs to this one.
  if (ipc_id != 0)
    m_session_owner[ipc_id] = m_conn->id;
  return ipc_id;
}

DWORD ServerImpl::OnEndSession(WEASEL_IPC_COMMAND uMsg,
                               DWORD wParam,
                               DWORD lParam) {
  if (!m_pRequestHandler)
    return 0;
  m_session_owner.erase(lParam);
  return m_pRequestHandler->RemoveSession(lParam);
}

DWORD ServerImpl::OnKeyEvent(WEASEL_IPC_COMMAND uMsg,
                             DWORD wParam,
                             DWORD lParam) {
  if (!m_pRequestHandler /* || !m_pSharedMemory*/)
    return 0;

  return m_pRequestHandler->ProcessKeyEvent(KeyEvent(wParam), lParam,
                                           _ReplyWriter());
}

// Kaoke (FIELD-4): "pid <n> (<exe path>)" of a client, for the log.
static std::wstring DescribeClientProcess(DWORD pid) {
  std::wstring what = L"pid " + std::to_wstring(pid);
  if (pid == 0)
    return what + L" (unknown)";
  HANDLE process =
      ::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
  if (process == NULL)
    return what;
  wchar_t path[MAX_PATH] = {0};
  DWORD len = MAX_PATH;
  if (::QueryFullProcessImageNameW(process, 0, path, &len))
    what += L" (" + std::wstring(path, len) + L")";
  ::CloseHandle(process);
  return what;
}

DWORD ServerImpl::OnShutdownServer(WEASEL_IPC_COMMAND uMsg,
                                   DWORD wParam,
                                   DWORD lParam) {
  // Kaoke (FIELD-4): who asked (KaokeServer.exe /quit or /restart, the
  // installer's /quit, KaokeDeployer, ...), so field logs show why a
  // server ended.
  kaoke::ServerLogInfo(
      L"shutdown requested over the IPC pipe by " +
      DescribeClientProcess(m_conn ? m_conn->client_pid : 0) + L"; stopping.");
  Stop();
  return 0;
}

DWORD ServerImpl::OnFocusIn(WEASEL_IPC_COMMAND uMsg,
                            DWORD wParam,
                            DWORD lParam) {
  if (!m_pRequestHandler)
    return 0;
  m_pRequestHandler->FocusIn(wParam, lParam);
  return 0;
}

DWORD ServerImpl::OnFocusOut(WEASEL_IPC_COMMAND uMsg,
                             DWORD wParam,
                             DWORD lParam) {
  if (!m_pRequestHandler)
    return 0;
  m_pRequestHandler->FocusOut(wParam, lParam);
  return 0;
}

DWORD ServerImpl::OnUpdateInputPosition(WEASEL_IPC_COMMAND uMsg,
                                        DWORD wParam,
                                        DWORD lParam) {
  if (!m_pRequestHandler)
    return 0;
  /*
   * 移位标志 = 1bit == 0
   * height: 0~127 = 7bit
   * top:-2048~2047 = 12bit（有符号）
   * left:-2048~2047 = 12bit（有符号）
   *
   * 高解析度下：
   * 移位标志 = 1bit == 1
   * height: 0~254 = 7bit（舍弃低1位）
   * top: -4096~4094 = 12bit（有符号，舍弃低1位）
   * left: -4096~4094 = 12bit（有符号，舍弃低1位）
   */
  RECT rc;
  int hi_res = (wParam >> 31) & 0x01;
  rc.left = ((wParam & 0x7ff) - (wParam & 0x800)) << hi_res;
  rc.top = (((wParam >> 12) & 0x7ff) - ((wParam >> 12) & 0x800)) << hi_res;
  const int width = 6;
  int height = ((wParam >> 24) & 0x7f) << hi_res;
  rc.right = rc.left + width;
  rc.bottom = rc.top + height;

  {
    using PPTLPFPMDPI = BOOL(WINAPI*)(HWND, LPPOINT);
    PPTLPFPMDPI PhysicalToLogicalPointForPerMonitorDPI =
        (PPTLPFPMDPI)::GetProcAddress(m_hUser32Module,
                                      "PhysicalToLogicalPointForPerMonitorDPI");
    POINT lt = {rc.left, rc.top};
    POINT rb = {rc.right, rc.bottom};
    PhysicalToLogicalPointForPerMonitorDPI(NULL, &lt);
    PhysicalToLogicalPointForPerMonitorDPI(NULL, &rb);
    rc = {lt.x, lt.y, rb.x, rb.y};
  }

  m_pRequestHandler->UpdateInputPosition(rc, lParam);
  return 0;
}

DWORD ServerImpl::OnStartMaintenance(WEASEL_IPC_COMMAND uMsg,
                                     DWORD wParam,
                                     DWORD lParam) {
  if (m_pRequestHandler)
    m_pRequestHandler->StartMaintenance();
  return 0;
}

DWORD ServerImpl::OnEndMaintenance(WEASEL_IPC_COMMAND uMsg,
                                   DWORD wParam,
                                   DWORD lParam) {
  if (m_pRequestHandler)
    m_pRequestHandler->EndMaintenance();
  return 0;
}

DWORD ServerImpl::OnCommitComposition(WEASEL_IPC_COMMAND uMsg,
                                      DWORD wParam,
                                      DWORD lParam) {
  if (m_pRequestHandler)
    m_pRequestHandler->CommitComposition(lParam);
  return 0;
}

DWORD ServerImpl::OnClearComposition(WEASEL_IPC_COMMAND uMsg,
                                     DWORD wParam,
                                     DWORD lParam) {
  if (m_pRequestHandler)
    m_pRequestHandler->ClearComposition(lParam);
  return 0;
}

DWORD ServerImpl::OnSelectCandidateOnCurrentPage(WEASEL_IPC_COMMAND uMsg,
                                                 DWORD wParam,
                                                 DWORD lParam) {
  if (m_pRequestHandler)
    m_pRequestHandler->SelectCandidateOnCurrentPage(wParam, lParam);
  return 0;
}

DWORD ServerImpl::OnHighlightCandidateOnCurrentPage(WEASEL_IPC_COMMAND uMsg,
                                                    DWORD wParam,
                                                    DWORD lParam) {
  if (m_pRequestHandler) {
    m_pRequestHandler->HighlightCandidateOnCurrentPage(wParam, lParam,
                                                       _ReplyWriter());
  }
  return 0;
}

DWORD ServerImpl::OnChangePage(WEASEL_IPC_COMMAND uMsg,
                               DWORD wParam,
                               DWORD lParam) {
  if (m_pRequestHandler) {
    m_pRequestHandler->ChangePage(wParam, lParam, _ReplyWriter());
  }
  return 0;
}

#define MAP_PIPE_MSG_HANDLE(__msg, __wParam, __lParam) \
  {                                                    \
    auto lParam = __lParam;                            \
    auto wParam = __wParam;                            \
    LRESULT _result = 0;                               \
    switch (__msg) {
#define PIPE_MSG_HANDLE(__msg, __func)       \
  case __msg:                                \
    _result = __func(__msg, wParam, lParam); \
    break;

#define END_MAP_PIPE_MSG_HANDLE(__result) \
  }                                       \
  __result = _result;                     \
  }

RequestHandler::EatLine ServerImpl::_ReplyWriter() {
  PipeConnection* conn = m_conn;
  return [conn](std::wstring& msg) -> bool {
    if (!conn)
      return false;
    conn->reply += msg;
    conn->has_reply = true;
    return true;
  };
}

static bool _IsAsciiCommand(DWORD wParam) {
  const UINT id = LOWORD(wParam);
  return id == ID_WEASELTRAY_ENABLE_ASCII || id == ID_WEASELTRAY_DISABLE_ASCII;
}

bool ServerImpl::_Owns(PipeConnection const& conn, DWORD ipc_id) const {
  if (ipc_id == 0)
    return false;
  auto it = m_session_owner.find(ipc_id);
  return it != m_session_owner.end() && it->second == conn.id;
}

bool ServerImpl::_Allowed(PipeConnection const& conn,
                          PipeMessage const& msg) const {
  switch (msg.Msg) {
    case WEASEL_IPC_START_SESSION:
      // Creates a session that belongs to `conn`.
      return true;
    case WEASEL_IPC_ECHO:
    case WEASEL_IPC_END_SESSION:
    case WEASEL_IPC_PROCESS_KEY_EVENT:
    case WEASEL_IPC_FOCUS_IN:
    case WEASEL_IPC_FOCUS_OUT:
    case WEASEL_IPC_UPDATE_INPUT_POS:
    case WEASEL_IPC_COMMIT_COMPOSITION:
    case WEASEL_IPC_CLEAR_COMPOSITION:
    case WEASEL_IPC_SELECT_CANDIDATE_ON_CURRENT_PAGE:
    case WEASEL_IPC_HIGHLIGHT_CANDIDATE_ON_CURRENT_PAGE:
    case WEASEL_IPC_CHANGE_PAGE:
      // The session id comes from the client: it must be one of its own.
      return _Owns(conn, msg.lParam);
    case WEASEL_IPC_TRAY_COMMAND:
      // lParam names the session that ENABLE/DISABLE_ASCII applies to; any
      // client may switch its own session. 0 means the active session (or
      // all, with global_ascii), which is a control command like the others.
      if (msg.lParam != 0 && _IsAsciiCommand(msg.wParam))
        return _Owns(conn, msg.lParam);
      return conn.may_control;
    case WEASEL_IPC_SHUTDOWN_SERVER:
    case WEASEL_IPC_START_MAINTENANCE:
    case WEASEL_IPC_END_MAINTENANCE:
      // Kaoke (M2): not from AppContainer or low-integrity clients, nor
      // from a client whose token could not be read.
      return conn.may_control;
    default:
      return false;
  }
}

void ServerImpl::_DropConnection(PipeConnection const& conn) {
  std::vector<DWORD> ids;
  for (auto it = m_session_owner.begin(); it != m_session_owner.end();) {
    if (it->second == conn.id) {
      ids.push_back(it->first);
      it = m_session_owner.erase(it);
    } else {
      ++it;
    }
  }
  if (!m_pRequestHandler)
    return;
  for (DWORD ipc_id : ids)
    m_pRequestHandler->RemoveSession(ipc_id);
}

DWORD ServerImpl::HandlePipeMessage(PipeConnection& conn,
                                    PipeMessage const& pipe_msg) {
  DWORD result = 0;
  // Kaoke (H1): a refused request gets 0 and no reply body, and nothing is
  // looked up or created for the session id it named.
  if (!_Allowed(conn, pipe_msg))
    return 0;
  m_conn = &conn;

  MAP_PIPE_MSG_HANDLE(pipe_msg.Msg, pipe_msg.wParam, pipe_msg.lParam)
  PIPE_MSG_HANDLE(WEASEL_IPC_ECHO, OnEcho)
  PIPE_MSG_HANDLE(WEASEL_IPC_START_SESSION, OnStartSession)
  PIPE_MSG_HANDLE(WEASEL_IPC_END_SESSION, OnEndSession)
  PIPE_MSG_HANDLE(WEASEL_IPC_PROCESS_KEY_EVENT, OnKeyEvent)
  PIPE_MSG_HANDLE(WEASEL_IPC_SHUTDOWN_SERVER, OnShutdownServer)
  PIPE_MSG_HANDLE(WEASEL_IPC_FOCUS_IN, OnFocusIn)
  PIPE_MSG_HANDLE(WEASEL_IPC_FOCUS_OUT, OnFocusOut)
  PIPE_MSG_HANDLE(WEASEL_IPC_UPDATE_INPUT_POS, OnUpdateInputPosition)
  PIPE_MSG_HANDLE(WEASEL_IPC_START_MAINTENANCE, OnStartMaintenance)
  PIPE_MSG_HANDLE(WEASEL_IPC_END_MAINTENANCE, OnEndMaintenance)
  PIPE_MSG_HANDLE(WEASEL_IPC_COMMIT_COMPOSITION, OnCommitComposition)
  PIPE_MSG_HANDLE(WEASEL_IPC_CLEAR_COMPOSITION, OnClearComposition);
  PIPE_MSG_HANDLE(WEASEL_IPC_SELECT_CANDIDATE_ON_CURRENT_PAGE,
                  OnSelectCandidateOnCurrentPage);
  PIPE_MSG_HANDLE(WEASEL_IPC_HIGHLIGHT_CANDIDATE_ON_CURRENT_PAGE,
                  OnHighlightCandidateOnCurrentPage);
  PIPE_MSG_HANDLE(WEASEL_IPC_CHANGE_PAGE, OnChangePage);
  PIPE_MSG_HANDLE(WEASEL_IPC_TRAY_COMMAND, OnCommand);
  END_MAP_PIPE_MSG_HANDLE(result);

  m_conn = nullptr;
  return result;
}

PipeServer::PipeServer(std::wstring&& pn_cmd, SECURITY_ATTRIBUTES* s)
    : PipeChannel(std::move(pn_cmd), s) {}

void PipeServer::_Log(const wchar_t* what, DWORD err) {
  // Kaoke (FIELD-4): to KaokeServer.log as well as the debugger.
  std::wstring msg = what;
  msg += L" (error ";
  msg += std::to_wstring(err);
  msg += L")";
  kaoke::ServerLogWarning(msg);
}

bool PipeServer::CreateFirstInstance() {
  listening = _CreateServerPipe(true);
  if (_Invalid(listening)) {
    DWORD err = ::GetLastError();
    if (err != ERROR_ACCESS_DENIED) {
      _Log(L"cannot create the first instance of the IPC pipe. Not serving.",
           err);
      return false;
    }
    // The name exists. After a restart that is usually our own pipe: apps
    // that talked to the previous KaokeServer keep their client handles until
    // their next write, and the name lives until every handle is closed. Try
    // exactly one ordinary instance, and keep it only if the pipe is this
    // user's and carries our DACL; otherwise someone else holds the name.
    listening = _CreateServerPipe(false);
    if (_Invalid(listening)) {
      _Log(L"another process holds the IPC pipe name. Not serving.",
           ::GetLastError());
      return false;
    }
    if (!_PipeOwnerIsCurrentUser(listening) || !_PipeDaclIsOurs(listening)) {
      _Log(L"the existing IPC pipe is not this user's (owner or DACL). "
           L"Not serving.",
           ERROR_ACCESS_DENIED);
      ::CloseHandle(listening);
      listening = INVALID_HANDLE_VALUE;
      return false;
    }
    if (!_RememberSecurity(listening)) {
      ::CloseHandle(listening);
      listening = INVALID_HANDLE_VALUE;
      return false;
    }
    _Log(L"joined the IPC pipe left by the previous KaokeServer", err);
    return true;
  }
  // Created by us with our descriptor, so the owner must be us; check anyway.
  if (!_PipeOwnerIsCurrentUser(listening)) {
    _Log(L"the IPC pipe's owner is not this user. Not serving.",
         ERROR_INVALID_OWNER);
    ::CloseHandle(listening);
    listening = INVALID_HANDLE_VALUE;
    return false;
  }
  if (!_RememberSecurity(listening)) {
    ::CloseHandle(listening);
    listening = INVALID_HANDLE_VALUE;
    return false;
  }
  return true;
}

bool PipeServer::_ReadSecurity(HANDLE pipe,
                               std::vector<BYTE>& owner,
                               std::vector<BYTE>& dacl) {
  PSID o = NULL;
  PACL d = NULL;
  PSECURITY_DESCRIPTOR sd = NULL;
  if (::GetSecurityInfo(pipe, SE_KERNEL_OBJECT,
                        OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION,
                        &o, NULL, &d, NULL, &sd) != ERROR_SUCCESS) {
    if (sd != NULL)
      ::LocalFree(sd);
    return false;
  }
  // A NULL DACL (everyone allowed) is never ours.
  const bool ok = o != NULL && ::IsValidSid(o) && d != NULL && ::IsValidAcl(d);
  if (ok) {
    const BYTE* ob = reinterpret_cast<const BYTE*>(o);
    const BYTE* db = reinterpret_cast<const BYTE*>(d);
    owner.assign(ob, ob + ::GetLengthSid(o));
    dacl.assign(db, db + d->AclSize);
  }
  ::LocalFree(sd);
  return ok;
}

bool PipeServer::_RememberSecurity(HANDLE pipe) {
  if (!_ReadSecurity(pipe, owner_at_start, dacl_at_start)) {
    _Log(L"cannot read the IPC pipe's owner and DACL. Not serving.",
         ::GetLastError());
    return false;
  }
  return true;
}

bool PipeServer::_SecurityUnchanged(HANDLE pipe) const {
  std::vector<BYTE> owner, dacl;
  return !owner_at_start.empty() && !dacl_at_start.empty() &&
         _ReadSecurity(pipe, owner, dacl) && owner == owner_at_start &&
         dacl == dacl_at_start;
}

bool PipeServer::_KeepSecurity(HANDLE pipe) {
  if (_SecurityUnchanged(pipe))
    return true;
  if (owner_at_start.empty() || dacl_at_start.empty()) {
    _Log(L"no saved owner and DACL of the IPC pipe. Stopping.",
         ERROR_INVALID_SECURITY_DESCR);
    return false;
  }
  // Kaoke (FIELD-4): the owner cannot be restored (no instance has
  // WRITE_OWNER, see _CreateServerPipe), and only elevated code of this user
  // or an administrator can set another owner: stop.
  std::vector<BYTE> owner_now, dacl_now;
  if (!_ReadSecurity(pipe, owner_now, dacl_now) || owner_now != owner_at_start) {
    _Log(L"the IPC pipe's owner changed (or cannot be read); it cannot be "
         L"restored. Stopping.",
         ERROR_INVALID_OWNER);
    return false;
  }
  // SetSecurityInfo takes a non-const pointer; give it a copy.
  std::vector<BYTE> dacl(dacl_at_start);
  const DWORD err =
      ::SetSecurityInfo(pipe, SE_KERNEL_OBJECT, DACL_SECURITY_INFORMATION,
                        NULL, NULL, reinterpret_cast<PACL>(dacl.data()), NULL);
  if (err != ERROR_SUCCESS || !_SecurityUnchanged(pipe)) {
    _Log(L"the IPC pipe's DACL changed and cannot be restored. Stopping.",
         err != ERROR_SUCCESS ? err : ERROR_INVALID_SECURITY_DESCR);
    return false;
  }
  _Log(L"the IPC pipe's DACL had changed; restored it, still serving",
       ERROR_INVALID_SECURITY_DESCR);
  return true;
}

bool PipeServer::_NextInstance(HANDLE held) {
  const bool ours = !_Invalid(held);
  // Restore first, so a DACL without this user's FILE_CREATE_PIPE_INSTANCE
  // cannot make the creation below fail with ERROR_ACCESS_DENIED.
  if (ours && !_KeepSecurity(held))
    return false;
  HANDLE next = _CreateServerPipe(false);
  if (_Invalid(next) && ours && ::GetLastError() == ERROR_ACCESS_DENIED) {
    // Changed again between the restore and the creation: once more.
    if (!_KeepSecurity(held))
      return false;
    next = _CreateServerPipe(false);
  }
  if (_Invalid(next)) {
    DWORD err = ::GetLastError();
    if (err == ERROR_ACCESS_DENIED) {
      _Log(L"another process holds the IPC pipe name. Stopping.", err);
      return false;
    }
    _Log(L"cannot create another IPC pipe instance; will retry", err);
    return true;
  }
  // Instances share the security descriptor of the first one. Without a
  // held instance, the name may have been free and someone else may have
  // created it: then this instance would be theirs, so never restore it.
  const bool kept = ours ? _KeepSecurity(next)
                         : _PipeOwnerIsCurrentUser(next) &&
                               _SecurityUnchanged(next);
  if (!kept || !_PipeOwnerIsCurrentUser(next)) {
    _Log(L"the IPC pipe's owner or DACL is not the one it had. Stopping.",
         ERROR_INVALID_OWNER);
    ::CloseHandle(next);
    return false;
  }
  listening = next;
  return true;
}

void PipeServer::Listen(ServerHandler const& handler,
                        DisconnectHandler const& on_disconnect) {
  // Kaoke: `listening` starts as the instance from CreateFirstInstance().
  // When a client connects, the next instance is created *before* the
  // connected one is handed to its thread, so this server always holds an
  // instance and the name never becomes free for another process to take.
  // Later instances do not use FILE_FLAG_FIRST_PIPE_INSTANCE.
  for (;;) {
    boost::this_thread::interruption_point();
    if (_Invalid(listening)) {
      // Only after a transient failure in _NextInstance; no instance held.
      if (!_NextInstance(INVALID_HANDLE_VALUE))
        return;
      if (_Invalid(listening)) {
        ::Sleep(1000);
        continue;
      }
    }
    if (!::ConnectNamedPipe(listening, NULL)) {
      DWORD err = ::GetLastError();
      if (err != ERROR_PIPE_CONNECTED) {
        // ERROR_NO_DATA: the client closed its end before we got here.
        // Reset this instance (it keeps holding the name) and wait again.
        ::DisconnectNamedPipe(listening);
        if (err != ERROR_NO_DATA)
          ::Sleep(100);  // unexpected; do not spin
        continue;
      }
      // ERROR_PIPE_CONNECTED: the client connected before ConnectNamedPipe.
    }
    HANDLE pipe = listening;
    listening = INVALID_HANDLE_VALUE;
    // Kaoke (M3): re-verify the pipe's owner and DACL at every accepted
    // connection, and before the next instance is created. If they changed
    // (e.g. someone granted another account access or
    // FILE_CREATE_PIPE_INSTANCE), _NextInstance restores them through
    // `pipe` and the server serves on; it stops (exits) only if they cannot
    // be restored.
    const bool unchanged = _SecurityUnchanged(pipe);
    if (!_NextInstance(pipe)) {
      _FinalizePipe(pipe);
      return;
    }
    if (!unchanged) {
      // This client connected while the DACL was not ours, so it may be
      // another account's: do not serve it. This user's apps reconnect.
      _Log(L"dropped a connection made while the IPC pipe's DACL was changed",
           ERROR_INVALID_SECURITY_DESCR);
      _FinalizePipe(pipe);
      continue;
    }
    const ULONGLONG id = ++last_connection;
    boost::thread th([&handler, &on_disconnect, pipe, id, this] {
      _ProcessPipeThread(pipe, id, handler, on_disconnect);
    });
  }
}

bool PipeServer::_ClientMayControl(HANDLE pipe) {
  // The client's token as the pipe captured it when the client connected
  // (identification level is enough to read it). Not the client process by
  // PID: that can be reused, and a medium server cannot open an elevated
  // process's token.
  //
  // A token that cannot be read means refused, whatever the error, also
  // ERROR_ACCESS_DENIED. That error is not proof of an elevated or SYSTEM
  // client: the security of the token the pipe captured follows the
  // client's own token, and a sandboxed client may duplicate its token with
  // a DACL of its choice and connect while impersonating that copy. Whether
  // elevated clients are readable is manual test 13E step 5; the log line
  // below shows the error there.
  if (!::ImpersonateNamedPipeClient(pipe)) {
    _Log(L"cannot identify a client; control commands from it are refused",
         ::GetLastError());
    return false;
  }
  HANDLE token = NULL;
  const BOOL opened =
      ::OpenThreadToken(::GetCurrentThread(), TOKEN_QUERY, TRUE, &token);
  const DWORD open_error = opened ? ERROR_SUCCESS : ::GetLastError();
  if (!::RevertToSelf()) {
    // Never go on running as the client.
    ::TerminateProcess(::GetCurrentProcess(), ERROR_CANNOT_IMPERSONATE);
  }
  if (!opened || token == NULL) {
    _Log(L"cannot read a client's token; control commands from it are "
         L"refused",
         open_error);
    return false;
  }
  const bool may = TokenSandboxState(token) == 0;
  ::CloseHandle(token);
  return may;
}

size_t PipeServer::_BuildReply(char* reply,
                               DWORD result,
                               PipeConnection const& conn) {
  *reinterpret_cast<DWORD*>(reply) = result;
  if (!conn.has_reply)
    return sizeof(DWORD);
  char* body = reply + sizeof(DWORD);
  const size_t cap = (buff_size - sizeof(DWORD)) / sizeof(wchar_t);
  const size_t n = conn.reply.size() < cap ? conn.reply.size() : cap;
  memset(body, 0, buff_size - sizeof(DWORD));
  memcpy(body, conn.reply.data(), n * sizeof(wchar_t));
  return buff_size;
}

void PipeServer::_ProcessPipeThread(HANDLE pipe,
                                    ULONGLONG id,
                                    ServerHandler const& handler,
                                    DisconnectHandler const& on_disconnect) {
  PipeConnection conn;
  conn.id = id;
  bool identified = false;
  try {
    // This connection's own buffers (M1).
    std::unique_ptr<char[]> request = std::make_unique<char[]>(buff_size);
    std::unique_ptr<char[]> reply = std::make_unique<char[]>(buff_size);
    for (;;) {
      PipeMessage msg{};
      _ReceiveMessage(pipe, &msg, sizeof(msg), request.get(), buff_size);
      if (!identified) {
        // Once per connection, after its first message (M2).
        conn.may_control = _ClientMayControl(pipe);
        // For the log only (FIELD-4); never used to decide anything.
        ULONG pid = 0;
        if (::GetNamedPipeClientProcessId(pipe, &pid))
          conn.client_pid = pid;
        identified = true;
      }
      conn.body = reinterpret_cast<const wchar_t*>(request.get());
      conn.body_chars = buff_size / sizeof(wchar_t);
      conn.reply.clear();
      conn.has_reply = false;
      const DWORD result = handler(conn, msg);
      conn.body = nullptr;
      conn.body_chars = 0;
      const size_t size = _BuildReply(reply.get(), result, conn);
      _WritePipe(pipe, size, reply.get());
    }
  } catch (...) {
  }
  _FinalizePipe(pipe);
  try {
    on_disconnect(conn);
  } catch (...) {
  }
}

// weasel::Server

Server::Server() : m_pImpl(new ServerImpl) {}

Server::~Server() {
  if (m_pImpl)
    delete m_pImpl;
}

int Server::Start() {
  return m_pImpl->Start();
}

int Server::Stop() {
  return m_pImpl->Stop();
}

int Server::Run() {
  return m_pImpl->Run();
}

void Server::SetRequestHandler(RequestHandler* pHandler) {
  m_pImpl->SetRequestHandler(pHandler);
}

void Server::AddMenuHandler(UINT uID, CommandHandler handler) {
  m_pImpl->AddMenuHandler(uID, handler);
}

HWND Server::GetHWnd() {
  return m_pImpl->m_hWnd;
}
