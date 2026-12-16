#include "stdafx.h"

#include <PipeChannel.h>
#include <WeaselIPC.h>
#include <aclapi.h>
#include <cstring>

#pragma comment(lib, "advapi32.lib")

using namespace weasel;
using namespace std;
using namespace boost;

#define _ThrowLastError throw ::GetLastError()
#define _ThrowCode(__c) throw __c
#define _ThrowIfNot(__c)                 \
  {                                      \
    DWORD err;                           \
    if ((err = ::GetLastError()) != __c) \
      throw err;                         \
  }

PipeChannelBase::PipeChannelBase(std::wstring&& pn_cmd,
                                 size_t bs = 4 * 1024,
                                 SECURITY_ATTRIBUTES* s = NULL)
    : pname(pn_cmd),
      write_stream(nullptr),
      buff_size(bs),
      buffer(std::make_unique<char[]>(bs)),
      hpipe(INVALID_HANDLE_VALUE),
      has_body(false),
      sa(s) {};

PipeChannelBase::PipeChannelBase(PipeChannelBase&& r)
    : write_stream(std::move(r.write_stream)),
      pname(std::move(r.pname)),
      buff_size(r.buff_size),
      buffer(std::move(r.buffer)),
      hpipe(r.hpipe),
      has_body(r.has_body),
      sa(r.sa) {
  // Kaoke: the handle moves; `r` must not close it too.
  r.hpipe = INVALID_HANDLE_VALUE;
}

PipeChannelBase::~PipeChannelBase() {
  // hpipe is only ever a client handle (server instances are owned by
  // PipeServer::Listen), so close it without DisconnectNamedPipe.
  _ClosePipe(hpipe);
}

bool PipeChannelBase::_Ensure(ULONGLONG deadline) {
  try {
    if (_Invalid(hpipe)) {
      hpipe = _Connect(pname.c_str(), deadline);
      return !_Invalid(hpipe);
    }
  } catch (...) {
    return false;
  }

  return true;
}

HANDLE PipeChannelBase::_Connect(const wchar_t* name, ULONGLONG deadline) {
  HANDLE pipe = INVALID_HANDLE_VALUE;
  // Kaoke: wait for a free instance until `deadline` at most (one budget of
  // about 5 s per IPC call, kWaitBudgetMs), not forever, so a pipe that stays
  // busy (e.g. a name squatted while KaokeServer is not running) cannot hang
  // the app that loaded the IME. No server at all fails at once
  // (_TryConnect throws ERROR_FILE_NOT_FOUND).
  while (_Invalid(pipe = _TryConnect())) {
    const ULONGLONG now = ::GetTickCount64();
    if (now >= deadline)
      _ThrowCode(static_cast<DWORD>(ERROR_PIPE_BUSY));
    const ULONGLONG left = deadline - now;
    ::WaitNamedPipe(name, static_cast<DWORD>(left < 500 ? left : 500));
  }
  DWORD mode = PIPE_READMODE_MESSAGE;
  if (!SetNamedPipeHandleState(pipe, &mode, NULL, NULL)) {
    DWORD err = ::GetLastError();
    ::CloseHandle(pipe);
    _ThrowCode(err);
  }
  return pipe;
}

HANDLE PipeChannelBase::_TryConnect() {
  // Exactly the rights the client uses, no GENERIC_WRITE (which includes
  // FILE_APPEND_DATA = FILE_CREATE_PIPE_INSTANCE). This equals what the `AC`
  // ACE grants (0x12018B, SecurityAttribute.cpp), so AppContainer clients
  // still open the pipe but cannot add server instances:
  //   FILE_GENERIC_READ: ReadFile, plus READ_CONTROL (owner check below),
  //     FILE_READ_ATTRIBUTES and SYNCHRONIZE;
  //   FILE_WRITE_DATA: WriteFile and FlushFileBuffers;
  //   FILE_WRITE_ATTRIBUTES: SetNamedPipeHandleState (PIPE_READMODE_MESSAGE).
  // SECURITY_IDENTIFICATION: the server may identify this client but never
  // impersonate it (KaokeServer does neither; this limits a rogue server).
  auto pipe = ::CreateFile(pname.c_str(),
                           FILE_GENERIC_READ | FILE_WRITE_DATA |
                               FILE_WRITE_ATTRIBUTES,
                           0, NULL, OPEN_EXISTING,
                           SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION,
                           NULL);
  if (!_Invalid(pipe)) {
    // connected to the pipe; use it only if this user's server created it.
    if (!_ServerIsCurrentUser(pipe)) {
      ::CloseHandle(pipe);
      _ThrowCode(static_cast<DWORD>(ERROR_ACCESS_DENIED));
    }
    return pipe;
  }
  // being busy is not really an error since we just need to wait.
  _ThrowIfNot(ERROR_PIPE_BUSY);
  // All pipe instances are busy
  return INVALID_HANDLE_VALUE;
}

// Kaoke: true for INVALID_HANDLE_VALUE (also the current-process pseudo
// handle) and NULL: never pass these to a pipe function or CloseHandle.
static inline bool _NoHandle(HANDLE h) {
  return h == INVALID_HANDLE_VALUE || h == NULL;
}

size_t PipeChannelBase::_WritePipe(HANDLE pipe, size_t s, char* b) {
  if (_NoHandle(pipe))
    _ThrowCode(static_cast<DWORD>(ERROR_INVALID_HANDLE));
  DWORD lwritten;
  if (!::WriteFile(pipe, b, s, &lwritten, NULL) || lwritten <= 0) {
    _ThrowLastError;
  }
  ::FlushFileBuffers(pipe);
  return lwritten;
}

void PipeChannelBase::_FinalizePipe(HANDLE& p) {
  // Take the handle out of its owner first, so it is closed at most once.
  HANDLE h = p;
  p = INVALID_HANDLE_VALUE;
  if (_NoHandle(h))
    return;
  ::DisconnectNamedPipe(h);
  ::CloseHandle(h);
}

void PipeChannelBase::_ClosePipe(HANDLE& p) {
  HANDLE h = p;
  p = INVALID_HANDLE_VALUE;
  if (_NoHandle(h))
    return;
  ::CloseHandle(h);
}

void PipeChannelBase::_Receive(HANDLE pipe, LPVOID msg, size_t rec_len) {
  _ReceiveMessage(pipe, msg, rec_len, buffer.get(), buff_size);
  has_body = false;
}

size_t PipeChannelBase::_ReceiveMessage(HANDLE pipe,
                                        LPVOID msg,
                                        size_t rec_len,
                                        char* body,
                                        size_t body_cap) {
  if (_NoHandle(pipe))
    _ThrowCode(static_cast<DWORD>(ERROR_INVALID_HANDLE));
  // Never leave data of an earlier message in `body`.
  memset(body, 0, body_cap);
  DWORD lread = 0;
  if (::ReadFile(pipe, msg, static_cast<DWORD>(rec_len), &lread, NULL)) {
    // The whole message was the header.
    if (lread != rec_len)
      _ThrowCode(static_cast<DWORD>(ERROR_INVALID_DATA));
    return 0;
  }
  _ThrowIfNot(ERROR_MORE_DATA);
  lread = 0;
  // ERROR_MORE_DATA again (the rest is longer than `body`) is an error too.
  if (!::ReadFile(pipe, body, static_cast<DWORD>(body_cap), &lread, NULL))
    _ThrowLastError;
  return lread;
}

HANDLE PipeChannelBase::_CreateServerPipe(bool first) {
  // Never fall back to the default security descriptor (which lets Everyone
  // read): no descriptor, no pipe.
  if (sa == NULL || sa->lpSecurityDescriptor == NULL || pname.empty()) {
    ::SetLastError(ERROR_INVALID_SECURITY_DESCR);
    return INVALID_HANDLE_VALUE;
  }
  DWORD open_mode =
      PIPE_ACCESS_DUPLEX | (first ? FILE_FLAG_FIRST_PIPE_INSTANCE : 0);
  return ::CreateNamedPipe(pname.c_str(), open_mode,
                           PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE |
                               PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
                           PIPE_UNLIMITED_INSTANCES, buff_size, buff_size, 0,
                           sa);
}

bool PipeChannelBase::_PipeOwnerIsCurrentUser(HANDLE pipe) {
  std::vector<BYTE> me;
  if (!GetCurrentUserAndSession(me, NULL))
    return false;
  PSID owner = NULL;
  PSECURITY_DESCRIPTOR sd = NULL;
  DWORD err = ::GetSecurityInfo(pipe, SE_KERNEL_OBJECT,
                                OWNER_SECURITY_INFORMATION, &owner, NULL, NULL,
                                NULL, &sd);
  bool same = err == ERROR_SUCCESS && owner != NULL && ::IsValidSid(owner) &&
              ::EqualSid(owner, me.data());
  if (sd != NULL)
    ::LocalFree(sd);
  return same;
}

bool PipeChannelBase::_ServerIsCurrentUser(HANDLE pipe) {
  // Primary check. KaokeServer makes its user SID the pipe's owner (O: in
  // SecurityAttribute.cpp, also when it runs elevated). Another account
  // cannot make this user's SID the owner of a pipe it creates (that needs
  // SeRestorePrivilege, i.e. an administrator), so a pipe created first by
  // another account fails here. Reading the owner needs only READ_CONTROL on
  // our own handle, which works in AppContainer and low-integrity clients.
  if (!_PipeOwnerIsCurrentUser(pipe))
    return false;

  // Extra check where possible: the server process's token. Reject a token
  // whose user differs from ours, whose integrity is below Medium, or that is
  // an AppContainer token: KaokeServer is none of these, but this user's own
  // low-integrity or AppContainer code could have created the pipe first
  // (residual risk in docs/identity.md). AppContainer clients usually cannot
  // open the server process, and medium clients cannot open an elevated
  // server's token; such failures, and failed queries, are "no information",
  // not a mismatch.
  std::vector<BYTE> me;
  if (!GetCurrentUserAndSession(me, NULL))
    return false;
  bool same = true;
  ULONG pid = 0;
  if (::GetNamedPipeServerProcessId(pipe, &pid)) {
    HANDLE process =
        ::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (process != NULL) {
      HANDLE token = NULL;
      if (::OpenProcessToken(process, TOKEN_QUERY, &token)) {
        std::vector<BYTE> server;
        if (GetTokenUserSid(token, server) &&
            !::EqualSid(server.data(), me.data()))
          same = false;
        if (same && _TokenIsSandboxed(token))
          same = false;
        ::CloseHandle(token);
      }
      ::CloseHandle(process);
    }
  }
  return same;
}

bool PipeChannelBase::_TokenIsSandboxed(HANDLE token) {
  DWORD len = 0;
  DWORD app_container = 0;
  if (::GetTokenInformation(token, TokenIsAppContainer, &app_container,
                            sizeof(app_container), &len) &&
      app_container != 0)
    return true;
  len = 0;
  ::GetTokenInformation(token, TokenIntegrityLevel, NULL, 0, &len);
  if (len == 0)
    return false;
  std::vector<BYTE> info(len);
  if (!::GetTokenInformation(token, TokenIntegrityLevel, info.data(), len,
                             &len))
    return false;
  PSID label = reinterpret_cast<TOKEN_MANDATORY_LABEL*>(info.data())->Label.Sid;
  if (label == NULL || !::IsValidSid(label))
    return false;
  UCHAR count = *::GetSidSubAuthorityCount(label);
  if (count == 0)
    return false;
  DWORD rid = *::GetSidSubAuthority(label, count - 1);
  return rid < SECURITY_MANDATORY_MEDIUM_RID;
}

bool PipeChannelBase::_PipeDaclIsOurs(HANDLE pipe) {
  if (sa == NULL || sa->lpSecurityDescriptor == NULL)
    return false;
  BOOL present = FALSE, defaulted = FALSE;
  PACL ours = NULL;
  if (!::GetSecurityDescriptorDacl(sa->lpSecurityDescriptor, &present, &ours,
                                   &defaulted) ||
      !present || ours == NULL)
    return false;
  PACL theirs = NULL;
  PSECURITY_DESCRIPTOR sd = NULL;
  if (::GetSecurityInfo(pipe, SE_KERNEL_OBJECT, DACL_SECURITY_INFORMATION,
                        NULL, NULL, &theirs, NULL, &sd) != ERROR_SUCCESS) {
    if (sd != NULL)
      ::LocalFree(sd);
    return false;
  }
  bool same = theirs != NULL && theirs->AceCount == ours->AceCount;
  for (WORD i = 0; same && i < ours->AceCount; ++i) {
    LPVOID a = NULL, b = NULL;
    if (!::GetAce(ours, i, &a) || !::GetAce(theirs, i, &b)) {
      same = false;
      break;
    }
    const ACE_HEADER* ha = static_cast<const ACE_HEADER*>(a);
    const ACE_HEADER* hb = static_cast<const ACE_HEADER*>(b);
    same = ha->AceSize == hb->AceSize && memcmp(a, b, ha->AceSize) == 0;
  }
  if (sd != NULL)
    ::LocalFree(sd);
  return same;
}
