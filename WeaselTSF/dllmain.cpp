// dllmain.cpp : Defines the entry point for the DLL application.
#include "stdafx.h"
#include "Globals.h"
#include <stdio.h>
#include <Windows.h>
#include <tchar.h>
#include <time.h>

BOOL WINAPI DllMain(HINSTANCE hInstance, DWORD dwReason, LPVOID pvReserved) {
  switch (dwReason) {
    case DLL_PROCESS_ATTACH:
      g_hInst = hInstance;
      // Kaoke (FIELD-2): no SetUnhandledExceptionFilter here. This DLL is
      // loaded into every app that has a text field (including the Start
      // menu's SearchHost.exe); it must not replace the host's process-wide
      // crash handling, and the filter pointed into this DLL even after TSF
      // unloaded it.
      if (!InitializeCriticalSectionAndSpinCount(&g_cs, 0))
        return FALSE;
      break;
    case DLL_PROCESS_DETACH:
      DeleteCriticalSection(&g_cs);
      break;
  }
  return TRUE;
}
