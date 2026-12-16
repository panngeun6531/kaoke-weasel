#pragma once

#include "Globals.h"

BOOL RegisterProfiles();
void UnregisterProfiles();
BOOL RegisterCategories();
void UnregisterCategories();
BOOL RegisterServer();
// FALSE if our CLSID or TIP key could not be deleted.
BOOL UnregisterServer();
