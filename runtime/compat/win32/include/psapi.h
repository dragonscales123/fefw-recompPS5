// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <windows.h>
struct PROCESS_MEMORY_COUNTERS {
    DWORD cb, PageFaultCount;
    SIZE_T PeakWorkingSetSize, WorkingSetSize, QuotaPeakPagedPoolUsage, QuotaPagedPoolUsage, QuotaPeakNonPagedPoolUsage, QuotaNonPagedPoolUsage,
        PagefileUsage, PeakPagefileUsage;
};
struct PROCESS_MEMORY_COUNTERS_EX : PROCESS_MEMORY_COUNTERS { SIZE_T PrivateUsage; };
BOOL GetProcessMemoryInfo(HANDLE h, PROCESS_MEMORY_COUNTERS* c, DWORD size);
union PSAPI_WORKING_SET_EX_BLOCK { ULONG_PTR Flags; struct { ULONG_PTR Valid : 1, ShareCount : 3, Win32Protection : 11, Shared : 1; }; };
struct PSAPI_WORKING_SET_EX_INFORMATION { PVOID VirtualAddress; PSAPI_WORKING_SET_EX_BLOCK VirtualAttributes; };
BOOL QueryWorkingSetEx(HANDLE h, PVOID info, DWORD size);
#define K32GetProcessMemoryInfo GetProcessMemoryInfo
