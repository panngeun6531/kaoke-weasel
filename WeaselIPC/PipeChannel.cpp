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
      received(0),
      sa(s) {};

PipeChannelBase::PipeChannelBase(PipeChannelBase&& r)
    : write_stream(std::move(r.write_stream)),
      pname(std::move(r.pname)),
      buff_size(r.buff_size),
      buffer(std::move(r.buffer)),
      hpipe(r.hpipe),
      has_body(r.has_body),
      received(r.received),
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
  received = 0;
  received = _ReceiveMessage(pipe, msg, rec_len, buffer.get(), buff_size);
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
  // Kaoke (M3): WRITE_DAC on every instance, so the server can restore the
  // pipe's DACL through any instance it holds if same-user code rewrites it
  // (PipeServer::_KeepSecurity). The right is granted when the instance is
  // created and a later DACL cannot take it away. This user's ACE (FA)
  // grants it. Kaoke (FIELD-4): never WRITE_OWNER: CreateNamedPipe of every
  // instance after the first fails with ERROR_ACCESS_DENIED when it asks for
  // WRITE_OWNER (whatever the DACL grants; reproduced on Windows 11 26100),
  // so each server stopped at its first client and no server ever served.
  DWORD open_mode = PIPE_ACCESS_DUPLEX | WRITE_DAC |
                    (first ? FILE_FLAG_FIRST_PIPE_INSTANCE : 0);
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

  // Second check: the server process's token. Reject a token whose user
  // differs from ours, whose integrity is below Medium, or that is an
  // AppContainer token: KaokeServer is none of these, but this user's own
  // low-integrity or AppContainer code could have created the pipe first,
  // or another account could serve it after a DACL rewrite (residual risk
  // in docs/identity.md).
  std::vector<BYTE> me;
  if (!GetCurrentUserAndSession(me, NULL))
    return false;
  // Kaoke (M3): only a sandboxed client (AppContainer or below Medium) may
  // accept a server it cannot inspect: it usually cannot open the server
  // process at all. A Medium or High client can always open its own user's
  // KaokeServer and read its token (the server runs at Medium: it refuses to
  // run sandboxed and hands an elevated start to the desktop shell), so for
  // it "cannot inspect" is evidence of another account's process: reject.
  // If our own state cannot be read, we are treated as not sandboxed.
  const bool no_info_ok = CurrentProcessSandboxState() == 1;
  ULONG pid = 0;
  if (!::GetNamedPipeServerProcessId(pipe, &pid))
    return no_info_ok;
  HANDLE process = ::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
  if (process == NULL)
    return no_info_ok;
  bool ok = no_info_ok;
  HANDLE token = NULL;
  if (::OpenProcessToken(process, TOKEN_QUERY, &token)) {
    std::vector<BYTE> server;
    if (!GetTokenUserSid(token, server)) {
      ok = no_info_ok;
    } else if (!::EqualSid(server.data(), me.data())) {
      ok = false;
    } else {
      const int sandboxed = TokenSandboxState(token);
      ok = sandboxed == 0 || (sandboxed < 0 && no_info_ok);
    }
    ::CloseHandle(token);
  }
  ::CloseHandle(process);
  return ok;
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
