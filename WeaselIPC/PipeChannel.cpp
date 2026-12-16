#include "stdafx.h"

#include <PipeChannel.h>
#include <WeaselIPC.h>
#include <aclapi.h>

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
      sa(r.sa) {};

PipeChannelBase::~PipeChannelBase() {
  _FinalizePipe(hpipe);
}

bool PipeChannelBase::_Ensure() {
  try {
    if (_Invalid(hpipe)) {
      hpipe = _Connect(pname.c_str());
      return !_Invalid(hpipe);
    }
  } catch (...) {
    return false;
  }

  return true;
}

HANDLE PipeChannelBase::_Connect(const wchar_t* name) {
  HANDLE pipe = INVALID_HANDLE_VALUE;
  // Kaoke: wait for a free instance for about 5 s at most, not forever, so a
  // pipe that stays busy (e.g. a name squatted while KaokeServer is not
  // running) cannot hang the app that loaded the IME.
  for (int tries = 0; _Invalid(pipe = _TryConnect()); ++tries) {
    if (tries >= 10)
      _ThrowCode(static_cast<DWORD>(ERROR_PIPE_BUSY));
    ::WaitNamedPipe(name, 500);
  }
  DWORD mode = PIPE_READMODE_MESSAGE;
  if (!SetNamedPipeHandleState(pipe, &mode, NULL, NULL)) {
    DWORD err = ::GetLastError();
    ::CloseHandle(pipe);
    _ThrowCode(err);
  }
  return pipe;
}

void PipeChannelBase::_Reconnect() {
  _FinalizePipe(hpipe);
  _Ensure();
}

HANDLE PipeChannelBase::_TryConnect() {
  // READ_CONTROL: needed to read the pipe's owner below.
  // SECURITY_IDENTIFICATION: the server may identify this client but never
  // impersonate it (KaokeServer does neither; this limits a rogue server).
  auto pipe = ::CreateFile(pname.c_str(),
                           GENERIC_READ | GENERIC_WRITE | READ_CONTROL, 0, NULL,
                           OPEN_EXISTING,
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

size_t PipeChannelBase::_WritePipe(HANDLE pipe, size_t s, char* b) {
  DWORD lwritten;
  if (!::WriteFile(pipe, b, s, &lwritten, NULL) || lwritten <= 0) {
    _ThrowLastError;
  }
  ::FlushFileBuffers(pipe);
  return lwritten;
}

void PipeChannelBase::_FinalizePipe(HANDLE& p) {
  if (!_Invalid(p)) {
    DisconnectNamedPipe(p);
    CloseHandle(p);
  }
  p = INVALID_HANDLE_VALUE;
}

void PipeChannelBase::_Receive(HANDLE pipe, LPVOID msg, size_t rec_len) {
  DWORD lread;
  BOOL success = ::ReadFile(pipe, msg, rec_len, &lread, NULL);
  if (!success) {
    _ThrowIfNot(ERROR_MORE_DATA);

    memset(buffer.get(), 0, buff_size);
    success = ::ReadFile(pipe, buffer.get(), buff_size, &lread, NULL);
    if (!success) {
      _ThrowLastError;
    }
  }
  has_body = false;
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

  // Extra check where possible: the user of the server process's token.
  // AppContainer clients usually cannot open the server process, and medium
  // clients cannot open an elevated server's token; those failures are not
  // a mismatch. Only a token user that differs from ours is.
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
        ::CloseHandle(token);
      }
      ::CloseHandle(process);
    }
  }
  return same;
}
