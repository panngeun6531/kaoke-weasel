#pragma once
#include <winnt.h>   // for security attributes constants
#include <aclapi.h>  // for ACL

namespace weasel {
// Kaoke: the security attributes of the IPC pipe. Only this user (and SYSTEM)
// may use the pipe; AppContainer and low-integrity processes of this user may
// connect. See "IPC security" in docs/identity.md of kaoke-typing.
class SecurityAttribute {
 private:
  PSECURITY_DESCRIPTOR pd;
  SECURITY_ATTRIBUTES sa;
  void _Init();

 public:
  SecurityAttribute() : pd(NULL) { _Init(); }
  ~SecurityAttribute();
  SecurityAttribute(const SecurityAttribute&) = delete;
  SecurityAttribute& operator=(const SecurityAttribute&) = delete;
  // False if the descriptor could not be built; the pipe must not be created.
  bool valid() const { return pd != NULL; }
  // Always non-null; its lpSecurityDescriptor is NULL when !valid(), which
  // PipeChannelBase::_CreateServerPipe refuses.
  SECURITY_ATTRIBUTES* get_attr();
};
};  // namespace weasel
