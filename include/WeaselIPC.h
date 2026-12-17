#pragma once
#include <WeaselIPCData.h>
#include <WeaselUtility.h>
#include <windows.h>
#include <sddl.h>
#include <functional>
#include <memory>
#include <vector>
#include <KeyEvent.h>

#define WEASEL_IPC_WINDOW L"KaokeTypingIPCWindow_1.0"
#define WEASEL_IPC_PIPE_NAME L"KaokeTypingNamedPipe"

#define WEASEL_IPC_METADATA_SIZE 1024
#define WEASEL_IPC_BUFFER_SIZE (4 * 1024)
#define WEASEL_IPC_BUFFER_LENGTH (WEASEL_IPC_BUFFER_SIZE / sizeof(WCHAR))
#define WEASEL_IPC_SHARED_MEMORY_SIZE \
  (sizeof(PipeMessage) + WEASEL_IPC_BUFFER_SIZE)

enum WEASEL_IPC_COMMAND {
  WEASEL_IPC_ECHO = (WM_APP + 1),
  WEASEL_IPC_START_SESSION,
  WEASEL_IPC_END_SESSION,
  WEASEL_IPC_PROCESS_KEY_EVENT,
  WEASEL_IPC_SHUTDOWN_SERVER,
  WEASEL_IPC_FOCUS_IN,
  WEASEL_IPC_FOCUS_OUT,
  WEASEL_IPC_UPDATE_INPUT_POS,
  WEASEL_IPC_START_MAINTENANCE,
  WEASEL_IPC_END_MAINTENANCE,
  WEASEL_IPC_COMMIT_COMPOSITION,
  WEASEL_IPC_CLEAR_COMPOSITION,
  WEASEL_IPC_TRAY_COMMAND,
  WEASEL_IPC_SELECT_CANDIDATE_ON_CURRENT_PAGE,
  WEASEL_IPC_HIGHLIGHT_CANDIDATE_ON_CURRENT_PAGE,
  WEASEL_IPC_CHANGE_PAGE,
  WEASEL_IPC_LAST_COMMAND
};

namespace weasel {
struct PipeMessage {
  WEASEL_IPC_COMMAND Msg;
  DWORD wParam;
  DWORD lParam;
};

struct IPCMetadata {
  enum { WINDOW_CLASS_LENGTH = 64 };
  UINT32 server_hwnd;
  WCHAR server_window_class[WINDOW_CLASS_LENGTH];
};

// 處理請求之物件
struct RequestHandler {
  using EatLine = std::function<bool(std::wstring&)>;
  RequestHandler() {}
  virtual ~RequestHandler() {}
  virtual void Initialize() {}
  virtual void Finalize() {}
  virtual DWORD FindSession(DWORD session_id) { return 0; }
  virtual DWORD AddSession(LPWSTR buffer, EatLine eat = 0) { return 0; }
  virtual DWORD RemoveSession(DWORD session_id) { return 0; }
  virtual BOOL ProcessKeyEvent(KeyEvent keyEvent,
                               DWORD session_id,
                               EatLine eat) {
    return FALSE;
  }
  virtual void CommitComposition(DWORD session_id) {}
  virtual void ClearComposition(DWORD session_id) {}
  virtual void SelectCandidateOnCurrentPage(size_t index, DWORD session_id) {}
  virtual bool HighlightCandidateOnCurrentPage(size_t index,
                                               DWORD session_id,
                                               EatLine eat) {
    return false;
  }
  virtual bool ChangePage(bool backward, DWORD session_id, EatLine eat) {
    return false;
  }
  virtual void FocusIn(DWORD param, DWORD session_id) {}
  virtual void FocusOut(DWORD param, DWORD session_id) {}
  virtual void UpdateInputPosition(RECT const& rc, DWORD session_id) {}
  virtual void StartMaintenance() {}
  virtual void EndMaintenance() {}
  virtual void SetOption(DWORD session_id, const std::string& opt, bool val) {}
  virtual void UpdateColorTheme(BOOL darkMode) {}
};

// 處理server端回應之物件
typedef std::function<bool(LPWSTR buffer, DWORD length)> ResponseHandler;

// 事件處理函數
typedef std::function<bool()> CommandHandler;

// 啟動服務進程之物件
typedef CommandHandler ServerLauncher;

// IPC實現類聲明

class ClientImpl;
class ServerImpl;

// IPC接口類

class Client {
 public:
  Client();
  virtual ~Client();

  // 连接到服务，必要时启动服务进程
  bool Connect(ServerLauncher launcher = 0);
  // 断开连接
  void Disconnect();
  // 终止服务
  void ShutdownServer();
  // 發起會話
  void StartSession();
  // 結束會話
  void EndSession();
  // 進入維護模式
  void StartMaintenance();
  // 退出維護模式
  void EndMaintenance();
  // 测试连接
  bool Echo();
  // 请求服务处理按键消息
  bool ProcessKeyEvent(KeyEvent const& keyEvent);
  // 上屏正在編輯的文字
  bool CommitComposition();
  // 清除正在編輯的文字
  bool ClearComposition();
  // 选择当前页面编号为index的候选
  bool SelectCandidateOnCurrentPage(size_t index);
  // 高亮当前页面编号为index的候选
  bool HighlightCandidateOnCurrentPage(size_t index);
  // 翻页，backward = true 向前翻，false向后翻
  bool ChangePage(bool backward);
  // 更新输入位置
  void UpdateInputPosition(RECT const& rc);
  // 输入窗口获得焦点
  void FocusIn();
  // 输入窗口失去焦点
  void FocusOut();
  // 托盤菜單
  void TrayCommand(UINT menuId);
  // 读取server返回的数据
  bool GetResponseData(ResponseHandler handler);

 private:
  ClientImpl* m_pImpl;
};

class Server {
 public:
  Server();
  virtual ~Server();

  // 初始化服务
  int Start();
  // 结束服务
  int Stop();
  // 消息循环
  int Run();

  void SetRequestHandler(RequestHandler* pHandler);
  void AddMenuHandler(UINT uID, CommandHandler handler);
  HWND GetHWnd();

 private:
  ServerImpl* m_pImpl;
};

// Kaoke: the pipe is named after the user's SID and the logon session, and
// both ends check that the other side is the same user (see "IPC security"
// in docs/identity.md of the kaoke-typing repository).

// Copies the user SID of `token` (opened with TOKEN_QUERY) into `sid`.
inline bool GetTokenUserSid(HANDLE token, std::vector<BYTE>& sid) {
  DWORD size = 0;
  ::GetTokenInformation(token, TokenUser, NULL, 0, &size);
  if (size == 0)
    return false;
  std::vector<BYTE> info(size);
  if (!::GetTokenInformation(token, TokenUser, info.data(), size, &size))
    return false;
  PSID user = reinterpret_cast<TOKEN_USER*>(info.data())->User.Sid;
  if (user == NULL || !::IsValidSid(user))
    return false;
  DWORD len = ::GetLengthSid(user);
  sid.assign(len, 0);
  return ::CopySid(len, sid.data(), user) != FALSE;
}

// The user SID and the session id of this process's token. The token is
// opened with TOKEN_QUERY only, which works in AppContainer and low-integrity
// processes too, and no other process is opened.
inline bool GetCurrentUserAndSession(std::vector<BYTE>& sid, DWORD* session) {
  HANDLE token = NULL;
  if (!::OpenProcessToken(::GetCurrentProcess(), TOKEN_QUERY, &token))
    return false;
  bool ok = GetTokenUserSid(token, sid);
  if (ok && session) {
    DWORD len = 0;
    ok = ::GetTokenInformation(token, TokenSessionId, session, sizeof(DWORD),
                               &len) != FALSE;
  }
  ::CloseHandle(token);
  return ok;
}

// Kaoke: whether `token` (opened with TOKEN_QUERY) is sandboxed, i.e. an
// AppContainer token or below Medium integrity. 1: sandboxed, 0: not
// (Medium or higher, not an AppContainer), -1: cannot tell.
inline int TokenSandboxState(HANDLE token) {
  DWORD len = 0;
  DWORD app_container = 0;
  if (!::GetTokenInformation(token, TokenIsAppContainer, &app_container,
                             sizeof(app_container), &len))
    return -1;
  if (app_container != 0)
    return 1;
  len = 0;
  ::GetTokenInformation(token, TokenIntegrityLevel, NULL, 0, &len);
  if (len == 0)
    return -1;
  std::vector<BYTE> info(len);
  if (!::GetTokenInformation(token, TokenIntegrityLevel, info.data(), len,
                             &len))
    return -1;
  PSID label = reinterpret_cast<TOKEN_MANDATORY_LABEL*>(info.data())->Label.Sid;
  if (label == NULL || !::IsValidSid(label))
    return -1;
  UCHAR count = *::GetSidSubAuthorityCount(label);
  if (count == 0)
    return -1;
  DWORD rid = *::GetSidSubAuthority(label, count - 1);
  return rid < SECURITY_MANDATORY_MEDIUM_RID ? 1 : 0;
}

// TokenSandboxState of this process's own token.
inline int CurrentProcessSandboxState() {
  HANDLE token = NULL;
  if (!::OpenProcessToken(::GetCurrentProcess(), TOKEN_QUERY, &token))
    return -1;
  const int state = TokenSandboxState(token);
  ::CloseHandle(token);
  return state;
}

// "S-1-5-21-..." for `sid`, or "" on failure.
inline std::wstring SidToString(PSID sid) {
  LPWSTR str = NULL;
  if (!::ConvertSidToStringSidW(sid, &str))
    return L"";
  std::wstring res(str);
  ::LocalFree(str);
  return res;
}

// \\.\pipe\KaokeTypingNamedPipe_<user SID>_<session id>, or "" if this
// process's user or session cannot be read (nothing can then connect to or
// create the pipe, so this fails closed).
inline std::wstring GetPipeName() {
  std::vector<BYTE> sid;
  DWORD session = 0;
  if (!GetCurrentUserAndSession(sid, &session))
    return L"";
  std::wstring sid_string = SidToString(sid.data());
  if (sid_string.empty())
    return L"";
  std::wstring pipe_name;
  pipe_name += L"\\\\.\\pipe\\";
  pipe_name += WEASEL_IPC_PIPE_NAME;
  pipe_name += L"_";
  pipe_name += sid_string;
  pipe_name += L"_";
  pipe_name += std::to_wstring(session);
  return pipe_name;
}

// Kaoke (FIELD-4): KaokeServer.exe creates a mutex of this name as the first
// thing after its T7 and L1 checks, before RIME or the pipe, and holds it
// until the process ends (WeaselServer.cpp). While it exists a server of this
// user is starting, initializing RIME, serving or shutting down in this
// session: a plain start exits, and the IME does not start another. The name
// is the one earlier builds created in ServerImpl::Start (escaped, so it does
// not depend on the source encoding), so their servers count too.
inline std::wstring ServerInstanceMutexName() {
  return std::wstring(L"(KAOKETYPING)Furandōru-Sukāretto-") +
         getUsername();
}

// True if the mutex above exists in this session. Opened for SYNCHRONIZE
// only and closed at once, so asking never keeps a dead server's mutex
// alive. ERROR_ACCESS_DENIED also means it exists.
inline bool ServerInstanceExists() {
  HANDLE mutex =
      ::OpenMutexW(SYNCHRONIZE, FALSE, ServerInstanceMutexName().c_str());
  if (mutex != NULL) {
    ::CloseHandle(mutex);
    return true;
  }
  return ::GetLastError() == ERROR_ACCESS_DENIED;
}
}  // namespace weasel
