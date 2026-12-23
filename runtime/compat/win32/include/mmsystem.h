// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <windows.h>
#define TIMERR_NOERROR 0u
// Sleeps are as fine as the host makes them; there is no timer period to ask for.
inline UINT timeBeginPeriod(UINT) { return TIMERR_NOERROR; }
inline UINT timeEndPeriod(UINT) { return TIMERR_NOERROR; }
