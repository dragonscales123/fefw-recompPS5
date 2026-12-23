// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <windows.h>
#define UNDNAME_COMPLETE 0u
#define UNDNAME_NO_ALLOCATION_LANGUAGE 0x10u
#define UNDNAME_NO_ACCESS_SPECIFIERS 0x80u
#define UNDNAME_NO_MEMBER_TYPE 0x200u
#define UNDNAME_NAME_ONLY 0x1000u
DWORD UnDecorateSymbolName(LPCSTR name, LPSTR out, DWORD n, DWORD flags);   // Itanium names (__cxa_demangle); 0 for any other
