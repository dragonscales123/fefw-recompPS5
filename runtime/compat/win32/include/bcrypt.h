// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <windows.h>
#define BCRYPT_USE_SYSTEM_PREFERRED_RNG 2u
#define BCRYPT_SUCCESS(s) ((s) >= 0)
NTSTATUS BCryptGenRandom(void* alg, UCHAR* buf, ULONG n, ULONG flags);
