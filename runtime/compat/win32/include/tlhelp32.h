// SPDX-License-Identifier: GPL-3.0-or-later
// Only this process's threads are listed: those the compat layer started, plus the main thread.
#pragma once
#include <windows.h>
#define TH32CS_SNAPTHREAD 4u
#define TH32CS_SNAPMODULE 8u
struct THREADENTRY32 { DWORD dwSize, cntUsage, th32ThreadID, th32OwnerProcessID; LONG tpBasePri, tpDeltaPri; DWORD dwFlags; };
HANDLE CreateToolhelp32Snapshot(DWORD flags, DWORD pid);
BOOL Thread32First(HANDLE h, THREADENTRY32* e);
BOOL Thread32Next(HANDLE h, THREADENTRY32* e);
