#pragma once
#include <WeaselIPC.h>
#include <map>
#include <Winnt.h>   // for security attributes constants
#include <aclapi.h>  // for ACL
#include <boost/thread.hpp>
#include <PipeChannel.h>

#include "SecurityAttribute.h"

namespace weasel {
class PipeServer;

/* Kaoke (M1): one client connection of the pipe server. Owned by that
   connection's thread, with its own request and reply buffers; the request
   handler sees it only while it holds the server's API lock. */
struct PipeConnection {
  /* Unique for this server run, never 0. */
  ULONGLONG id = 0;
  /* Kaoke (M2): the client is Medium integrity or higher and not an
     AppContainer, so it may send control commands (shutdown, maintenance,
     tray commands). False if that could not be established. */
  bool may_control = false;
  /* Kaoke (FIELD-4): the client's process id when it connected, for the
     log only (a process id can be reused, so never for a decision). */
  DWORD client_pid = 0;
  /* The body of the request being handled (zero padded), `body_chars` long. */
  const wchar_t* body = nullptr;
  size_t body_chars = 0;
  /* The reply body written by the handler (RequestHandler::EatLine). */
  std::wstring reply;
  bool has_reply = false;
};

typedef CWinTraits<WS_DISABLED, WS_EX_TRANSPARENT> ServerWinTraits;

class ServerImpl : public CWindowImpl<ServerImpl, CWindow, ServerWinTraits>
// class ServerImpl
{
 public:
  DECLARE_WND_CLASS(WEASEL_IPC_WINDOW)

  BEGIN_MSG_MAP(WEASEL_IPC_WINDOW)
  MESSAGE_HANDLER(WM_CREATE, OnCreate)
  MESSAGE_HANDLER(WM_DESTROY, OnDestroy)
  MESSAGE_HANDLER(WM_CLOSE, OnClose)
  MESSAGE_HANDLER(WM_QUERYENDSESSION, OnQueryEndSystemSession)
  MESSAGE_HANDLER(WM_ENDSESSION, OnEndSystemSession)
  MESSAGE_HANDLER(WM_DWMCOLORIZATIONCOLORCHANGED, OnColorChange)
  MESSAGE_HANDLER(WM_SETTINGCHANGE, OnColorChange)
  MESSAGE_HANDLER(WM_COMMAND, OnCommand)
  END_MSG_MAP()

  LRESULT OnColorChange(UINT uMsg,
                        WPARAM wParam,
                        LPARAM lParam,
                        BOOL& bHandled);
  LRESULT OnCreate(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL& bHandled);
  LRESULT OnClose(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL& bHandled);
  LRESULT OnDestroy(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL& bHandled);
  LRESULT OnQueryEndSystemSession(UINT uMsg,
                                  WPARAM wParam,
                                  LPARAM lParam,
                                  BOOL& bHandled);
  LRESULT OnEndSystemSession(UINT uMsg,
                             WPARAM wParam,
                             LPARAM lParam,
                             BOOL& bHandled);
  LRESULT OnCommand(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL& bHandled);
  DWORD OnCommand(WEASEL_IPC_COMMAND uMsg, DWORD wParam, DWORD lParam);
  DWORD OnEcho(WEASEL_IPC_COMMAND uMsg, DWORD wParam, DWORD lParam);
  DWORD OnStartSession(WEASEL_IPC_COMMAND uMsg, DWORD wParam, DWORD lParam);
  DWORD OnEndSession(WEASEL_IPC_COMMAND uMsg, DWORD wParam, DWORD lParam);
  DWORD OnKeyEvent(WEASEL_IPC_COMMAND uMsg, DWORD wParam, DWORD lParam);
  DWORD OnShutdownServer(WEASEL_IPC_COMMAND uMsg, DWORD wParam, DWORD lParam);
  DWORD OnFocusIn(WEASEL_IPC_COMMAND uMsg, DWORD wParam, DWORD lParam);
  DWORD OnFocusOut(WEASEL_IPC_COMMAND uMsg, DWORD wParam, DWORD lParam);
  DWORD OnUpdateInputPosition(WEASEL_IPC_COMMAND uMsg,
                              DWORD wParam,
                              DWORD lParam);
  DWORD OnStartMaintenance(WEASEL_IPC_COMMAND uMsg, DWORD wParam, DWORD lParam);
  DWORD OnEndMaintenance(WEASEL_IPC_COMMAND uMsg, DWORD wParam, DWORD lParam);
  DWORD OnCommitComposition(WEASEL_IPC_COMMAND uMsg,
                            DWORD wParam,
                            DWORD lParam);
  DWORD OnClearComposition(WEASEL_IPC_COMMAND uMsg, DWORD wParam, DWORD lParam);
  DWORD OnSelectCandidateOnCurrentPage(WEASEL_IPC_COMMAND uMsg,
                                       DWORD wParam,
                                       DWORD lParam);
  DWORD OnHighlightCandidateOnCurrentPage(WEASEL_IPC_COMMAND uMsg,
                                          DWORD wParam,
                                          DWORD lParam);
  DWORD OnChangePage(WEASEL_IPC_COMMAND uMsg, DWORD wParam, DWORD lParam);

 public:
  ServerImpl();
  ~ServerImpl();

  int Start();
  int Stop();
  int Run();

  void SetRequestHandler(RequestHandler* pHandler) {
    m_pRequestHandler = pHandler;
  }
  void AddMenuHandler(UINT uID, CommandHandler& handler) {
    m_MenuHandlers[uID] = handler;
  }

 private:
  void _Finailize();
  /* Called with g_api_mutex held. Returns the reply code; the reply body
     goes into `conn`. */
  DWORD HandlePipeMessage(PipeConnection& conn, PipeMessage const& pipe_msg);
  /* EatLine that appends to the reply of the request being handled. */
  RequestHandler::EatLine _ReplyWriter();
  /* Kaoke (H1): whether `conn` may make this request. Session requests
     must name a session that `conn` created. Under g_api_mutex. */
  bool _Allowed(PipeConnection const& conn, PipeMessage const& msg) const;
  /* True if `ipc_id` is a session created on `conn`. */
  bool _Owns(PipeConnection const& conn, DWORD ipc_id) const;
  /* Ends the sessions of a connection that has gone away. */
  void _DropConnection(PipeConnection const& conn);

  /* Kaoke (H1): which connection created each session (ipc id ->
     PipeConnection::id). Under g_api_mutex. */
  std::map<DWORD, ULONGLONG> m_session_owner;
  /* A client has one session at a time; a few more allow for sessions that
     were dropped (e.g. by maintenance) and not yet ended. */
  static constexpr size_t kMaxSessionsPerConnection = 8;

  /* The connection whose request is being handled (under g_api_mutex). */
  PipeConnection* m_conn = nullptr;
  /* Given to the pipe server's connection threads by reference, so they
     live as long as this object (not only as long as Run()). */
  std::function<DWORD(PipeConnection&, PipeMessage const&)> m_listener;
  std::function<void(PipeConnection&)> m_on_disconnect;

  // Kaoke: `sa` is declared (so constructed) before `channel`, which keeps a
  // pointer to it, and destroyed after it.
  SecurityAttribute sa;
  std::unique_ptr<PipeServer> channel;
  std::unique_ptr<boost::thread> pipeThread;
  RequestHandler* m_pRequestHandler;  // reference
  std::map<UINT, CommandHandler> m_MenuHandlers;
  HMODULE m_hUser32Module;
  BOOL m_darkMode;
};

}  // namespace weasel
