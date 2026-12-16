#include "stdafx.h"
#include "SecurityAttribute.h"
#include <WeaselIPC.h>
#include <Sddl.h>
#include <string>
#include <vector>

#pragma comment(lib, "advapi32.lib")

namespace weasel {

void SecurityAttribute::_Init() {
  sa.nLength = sizeof(SECURITY_ATTRIBUTES);
  sa.lpSecurityDescriptor = NULL;
  // Kaoke: pipe handles are never inherited by child processes.
  sa.bInheritHandle = FALSE;

  // The user SID of this process's token. An elevated KaokeServer has the
  // same user SID (only its groups and integrity level differ).
  std::vector<BYTE> sid;
  if (!GetCurrentUserAndSession(sid, NULL))
    return;
  std::wstring user = SidToString(sid.data());
  if (user.empty())
    return;

  // O:  the owner is this user, also when elevated (the default owner of an
  //     elevated process is BUILTIN\Administrators). Clients compare the
  //     pipe's owner with their own user SID (PipeChannel.cpp).
  // S:  low mandatory label, no write-up: low-integrity clients (IE
  //     protected mode, UWP) may connect.
  // D:  full access for SYSTEM and this user only (upstream also had
  //     Everyone); AC (ALL APPLICATION PACKAGES) lets this user's AppContainer
  //     apps through the AppContainer half of the access check. Other
  //     accounts, and their AppContainer apps, match no ACE.
  std::wstring sddl = L"O:" + user +
                      L"S:(ML;;NW;;;LW)"
                      L"D:(A;;FA;;;SY)(A;;FA;;;" +
                      user + L")(A;;FA;;;AC)";
  if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(
          sddl.c_str(), SDDL_REVISION_1, &pd, NULL)) {
    pd = NULL;
    return;
  }
  sa.lpSecurityDescriptor = pd;
}

SecurityAttribute::~SecurityAttribute() {
  if (pd != NULL) {
    LocalFree(pd);
    pd = NULL;
  }
}

SECURITY_ATTRIBUTES* SecurityAttribute::get_attr() {
  return &sa;
}
};  // namespace weasel
