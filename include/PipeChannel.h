#pragma once
#include <string>
#include <memory>
#include <windows.h>
#include <boost/interprocess/streams/bufferstream.hpp>
#include <boost/thread.hpp>

namespace weasel {

class PipeChannelBase {
 public:
  using Stream = boost::interprocess::wbufferstream;

  PipeChannelBase(std::wstring&& pn_cmd, size_t bs, SECURITY_ATTRIBUTES* s);
  PipeChannelBase(PipeChannelBase&& r);
  ~PipeChannelBase();

 protected:
  /* Kaoke: every client call (Connect(), Transact()) gets one wait budget
     of about this long for connecting, including the one reconnect after a
     failed write, so an IPC call cannot freeze the app for 10-15 s. */
  static constexpr ULONGLONG kWaitBudgetMs = 5000;
  static ULONGLONG _Deadline() { return ::GetTickCount64() + kWaitBudgetMs; }
  /* To ensure connection before operation; waits until `deadline` at most */
  bool _Ensure(ULONGLONG deadline);
  bool _Ensure() { return _Ensure(_Deadline()); }
  /* Connect pipe as client; waits for a busy pipe until `deadline` at most */
  HANDLE _Connect(const wchar_t* name, ULONGLONG deadline);
  /* Try to connect for one time */
  HANDLE _TryConnect();
  size_t _WritePipe(HANDLE p, size_t s, char* b);
  /* Kaoke: `p` is the single owner of its handle. Both functions set `p` to
     INVALID_HANDLE_VALUE *before* closing, and never close INVALID_HANDLE_VALUE
     (which is also the current-process pseudo handle) or NULL, so a handle is
     closed at most once and a closed value is never used again. Processes
     with strict handle checking (e.g. the Start menu's SearchHost.exe) die on
     any use of a closed handle (FIELD-2). */
  /* Server: disconnect and close one server instance. */
  void _FinalizePipe(HANDLE& p);
  /* Client: close the client end (DisconnectNamedPipe is for servers). */
  void _ClosePipe(HANDLE& p);
  /* Client: read one reply into `msg` and this channel's buffer. */
  void _Receive(HANDLE pipe, LPVOID msg, size_t rec_len);
  /* Kaoke (M1): read one message from `pipe`: its first `rec_len` bytes into
     `msg`, the rest (if any) into `body`, which is zeroed first and holds
     `body_cap` bytes. Returns the number of body bytes read. Touches no
     member, so each server connection reads into its own buffers. Throws a
     DWORD on any pipe error, a short header or a message too long for
     `body`. */
  static size_t _ReceiveMessage(HANDLE pipe,
                                LPVOID msg,
                                size_t rec_len,
                                char* body,
                                size_t body_cap);
  /* Server: create one instance of the pipe (not yet connected). With
     `first`, FILE_FLAG_FIRST_PIPE_INSTANCE is used, so this fails with
     ERROR_ACCESS_DENIED if any process already holds the name. Returns
     INVALID_HANDLE_VALUE (last error set) on failure, and never creates a
     pipe without this channel's security attributes. */
  HANDLE _CreateServerPipe(bool first);
  /* True only if the pipe's owner SID is this process's user SID. */
  static bool _PipeOwnerIsCurrentUser(HANDLE pipe);
  /* Server: true only if the pipe's DACL is, ACE for ACE, the DACL of this
     channel's security attributes. */
  bool _PipeDaclIsOurs(HANDLE pipe);
  /* Client: true only if the server end of `pipe` belongs to this user.
     A client that is not sandboxed also requires that it could inspect the
     server process (M3). */
  static bool _ServerIsCurrentUser(HANDLE pipe);
  inline bool _Invalid(HANDLE p) const { return p == INVALID_HANDLE_VALUE; }

 protected:
  std::wstring pname;
  HANDLE hpipe;

  bool has_body;
  /* Client (L4): bytes of reply body that the last Transact read into
     `buffer`; 0 if it read none or failed. The reply parser never reads
     further. */
  size_t received;
  const size_t buff_size;
  std::unique_ptr<char[]> buffer;
  std::unique_ptr<Stream> write_stream;

 private:
  /* Security attributes */
  SECURITY_ATTRIBUTES* sa;
};

/* Pipe based IPC channel */
template <typename _TyMsg,
          typename _TyRes = DWORD,
          size_t _MsgSize = sizeof(_TyMsg),
          size_t _ResSize = sizeof(_TyRes)>
class PipeChannel : public PipeChannelBase {
 public:
  /* Type definitions */

  using Ptr = std::shared_ptr<PipeChannel>;
  using UPtr = std::unique_ptr<PipeChannel>;
  using Msg = _TyMsg;
  using Res = _TyRes;

  enum class ChannalCommand { NEW_MSG_PIPE, REFRESH };

 public:
  PipeChannel(std::wstring&& pn_cmd,
              SECURITY_ATTRIBUTES* s = NULL,
              size_t bs = 64 * 1024)
      : PipeChannelBase(std::move(pn_cmd), bs, s) {}

 public:
  /* Common pipe operations */

  bool Connect() { return _Ensure(); }
  bool Connected() const { return !_Invalid(hpipe); }
  void Disconnect() { _ClosePipe(hpipe); }

  /* Write data to buffer */

  template <typename _TyWrite>
  void Write(_TyWrite cnt) {
    has_body = true;
    _BufferWriteStream() << cnt;
  }

  /* Write data to buffer */
  template <typename _TyWrite>
  PipeChannel& operator<<(_TyWrite cnt) {
    Write(cnt);
    return *this;
  }

  /* Client: send `msg` (and the buffered body) and read the reply. Throws a
     DWORD error code if there is no server or the pipe fails. */
  _TyRes Transact(Msg& msg) {
    received = 0;
    const ULONGLONG deadline = _Deadline();
    if (!_Ensure(deadline)) {
      ClearBufferStream();
      throw static_cast<DWORD>(ERROR_PIPE_NOT_CONNECTED);
    }
    _SendRequest(msg, deadline);
    try {
      return _ReceiveResponse();
    } catch (...) {
      // The reply was not read (whole or in part): this connection is out of
      // step, so drop it; the next call connects afresh.
      _ClosePipe(hpipe);
      throw;
    }
  }

  void ClearBufferStream() {
    has_body = false;
    if (write_stream != nullptr) {
      delete write_stream.release();
      write_stream.reset(nullptr);
    }
  }

  char* SendBuffer() const { return buffer.get() + _MsgSize; }

  char* ReceiveBuffer() const { return buffer.get() + _ResSize; }

  template <typename _TyHandler>
  bool HandleResponseData(_TyHandler const& handler) {
    if (!handler) {
      return false;
    }

    // Kaoke (L4): only the reply body that was actually received (the rest
    // of the buffer is zeroed, and may hold this client's own request).
    const size_t len = received < buff_size ? received : buff_size;
    return handler((LPWSTR)buffer.get(), (UINT)(len / sizeof(wchar_t)));
  }

 protected:
  /* Client: write a request to the server on `hpipe`. If the write fails
     (e.g. KaokeServer restarted), reconnect once within the caller's wait
     budget and retry on the *new* handle. Never retry on the old handle: it
     is closed by then and its value may already belong to an unrelated
     object in this process. Throws a DWORD if there is no new connection or
     the retry fails too. */
  void _SendRequest(Msg& msg, ULONGLONG deadline) {
    char* pbuff = buffer.get();
    *reinterpret_cast<Msg*>(pbuff) = msg;
    size_t data_sz = has_body ? buff_size : _MsgSize;

    try {
      _WritePipe(hpipe, data_sz, pbuff);
    } catch (...) {
      _ClosePipe(hpipe);
      if (!_Ensure(deadline)) {
        ClearBufferStream();
        throw static_cast<DWORD>(ERROR_PIPE_NOT_CONNECTED);
      }
      try {
        _WritePipe(hpipe, data_sz, pbuff);
      } catch (...) {
        _ClosePipe(hpipe);
        ClearBufferStream();
        throw;
      }
    }
    ClearBufferStream();
  }

  /* Kaoke (M1): the server no longer replies through this channel's shared
     buffer: every connection builds and writes its reply in its own buffer
     (PipeServer::_ProcessPipeThread in WeaselServerImpl.cpp). A server write
     never reconnects (a server never connects as a client). */

  _TyRes _ReceiveResponse() {
    _TyRes result;
    _Receive(hpipe, &result, sizeof(result));
    return result;
  }

  Stream& _BufferWriteStream() {
    if (write_stream == nullptr) {
      char* pbuff = (char*)buffer.get() + _MsgSize;
      memset(pbuff, 0, buff_size - _MsgSize);
      write_stream =
          std::make_unique<Stream>((wchar_t*)pbuff, _SendBufferSizeW());
    }
    return *write_stream;
  }

 private:
  inline size_t _SendBufferSizeW() const {
    return (buff_size - _MsgSize) * sizeof(char) / sizeof(wchar_t);
  }

  inline size_t _ReceiveBufferSizeW() const {
    return (buff_size - _ResSize) * sizeof(char) / sizeof(wchar_t);
  }
};
};  // namespace weasel
