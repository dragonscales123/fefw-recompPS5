// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <windows.h>
enum AVRT_PRIORITY { AVRT_PRIORITY_VERYLOW = -2, AVRT_PRIORITY_LOW, AVRT_PRIORITY_NORMAL, AVRT_PRIORITY_HIGH, AVRT_PRIORITY_CRITICAL };
// No multimedia class scheduler: callers fall back to SetThreadPriority.
inline HANDLE AvSetMmThreadCharacteristicsW(LPCWSTR, LPDWORD) { SetLastError(ERROR_CALL_NOT_IMPLEMENTED); return nullptr; }
inline HANDLE AvSetMmThreadCharacteristicsA(LPCSTR, LPDWORD) { SetLastError(ERROR_CALL_NOT_IMPLEMENTED); return nullptr; }
inline BOOL AvSetMmThreadPriority(HANDLE, AVRT_PRIORITY) { return FALSE; }
inline BOOL AvRevertMmThreadCharacteristics(HANDLE) { return FALSE; }
