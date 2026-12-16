// Kaoke Typing: at which level this process runs (sandboxed, Medium,
// elevated), so that KaokeServer.exe and KaokeDeployer.exe work only at the
// level they are meant for. See docs/identity.md, "IPC security".
#pragma once

#include <windows.h>
#include <string>
#include <vector>
#include <WeaselIPC.h>

#pragma comment(lib, "advapi32.lib")

namespace kaoke {

enum class Level {
  // Medium integrity, or a full token without UAC split (UAC off, built-in
  // Administrator): the user's normal apps run at this level too.
  kNormal,
  // Elevated through UAC (TokenElevationTypeFull): the user's normal apps
  // run un-elevated, with the linked limited token.
  kElevated,
  // AppContainer, or below Medium integrity (e.g. a sandboxed browser
  // process or a low-integrity app).
  kSandboxed,
  // The token could not be read.
  kUnknown,
};

// The level of `token` (opened with TOKEN_QUERY).
inline Level TokenLevel(HANDLE token) {
  const int sandboxed = weasel::TokenSandboxState(token);
  if (sandboxed < 0)
    return Level::kUnknown;
  if (sandboxed > 0)
    return Level::kSandboxed;
  TOKEN_ELEVATION_TYPE type = TokenElevationTypeDefault;
  DWORD len = 0;
  if (!::GetTokenInformation(token, TokenElevationType, &type, sizeof(type),
                             &len))
    return Level::kUnknown;
  return type == TokenElevationTypeFull ? Level::kElevated : Level::kNormal;
}

// The level of this process.
inline Level ProcessLevel() {
  HANDLE token = NULL;
  if (!::OpenProcessToken(::GetCurrentProcess(), TOKEN_QUERY, &token))
    return Level::kUnknown;
  const Level level = TokenLevel(token);
  ::CloseHandle(token);
  return level;
}

}  // namespace kaoke
