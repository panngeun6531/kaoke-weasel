// Kaoke Typing: the settings command-line actions of KaokeDeployer.exe
// (/kaoke-suggest, /kaoke-select-key, /kaoke-add-phrase). For CI and testing
// (R8, R9). The actions themselves are in kaoke/KaokeActions.h.
#pragma once

#include <windows.h>

class Configurator;

// True if the arguments start with "/kaoke-" (an action; the hand-off
// marker is already cut off by kaoke::TakeHandOffMarker).
bool IsKaokeCli(LPCWSTR cmdline);

// Parses CommandLineToArgvW(GetCommandLineW()) and runs the action. Returns
// the Global Constraints exit codes: 0 done, 1 failed, 3 refused (the user's
// file is not understood), 4 bad arguments or input; never 2 (the hand-off
// code). Shows no window, prints nothing and logs no phrase text. Called with
// the exclusive deployer mutex held, after the elevation hand-off.
int RunKaokeCli(Configurator& configurator);
