// SPDX-License-Identifier: GPL-3.0-or-later
// The Microsoft C runtime names the sources use, over the standard library (runtime/compat/win32). Included before every source of a
// build without Windows (-include), as the names need no header there.
#pragma once
#include <strings.h>
#include <x86intrin.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <cwchar>
#include <cwctype>
#include "nxwin_std.h"

#ifndef __forceinline
#define __forceinline inline __attribute__((always_inline))
#endif
#define _alloca __builtin_alloca
#define __cdecl
#define __stdcall
#define __int64 long long

using errno_t = int;
inline int _stricmp(const char* a, const char* b) { return strcasecmp(a, b); }
inline int _strnicmp(const char* a, const char* b, size_t n) { return strncasecmp(a, b, n); }
inline int _wcsnicmp(const wchar_t* a, const wchar_t* b, size_t n) {
    for (; n; ++a, ++b, --n) {
        const wint_t x = towlower(static_cast<wint_t>(*a)), y = towlower(static_cast<wint_t>(*b));
        if (x != y) return x < y ? -1 : 1;
        if (!x) return 0;
    }
    return 0;
}
inline int _wcsicmp(const wchar_t* a, const wchar_t* b) { return _wcsnicmp(a, b, static_cast<size_t>(-1)); }
inline int _wcsicmp(const char* a, const wchar_t* b) {      // a path's text against a wide literal (ASCII letters)
    for (; *a || *b; ++a, ++b) {
        const wint_t x = towlower(static_cast<unsigned char>(*a)), y = towlower(static_cast<wint_t>(*b));
        if (x != y) return x < y ? -1 : 1;
    }
    return 0;
}
inline errno_t _putenv_s(const char* name, const char* value) { return *value ? setenv(name, value, 1) : unsetenv(name); }
inline errno_t strcpy_s(char* d, size_t cap, const char* s) {
    if (!cap) return 34;
    const size_t n = strlen(s);
    if (n >= cap) { *d = 0; return 34; }
    memcpy(d, s, n + 1);
    return 0;
}
template <size_t N> inline errno_t strcpy_s(char (&d)[N], const char* s) { return strcpy_s(d, N, s); }
inline errno_t fopen_s(FILE** f, const char* path, const char* mode) { *f = fopen(path, mode); return *f ? 0 : 2; }
FILE* _wfopen(const wchar_t* path, const wchar_t* mode);
FILE* _wfopen(const char* path, const wchar_t* mode);
inline errno_t _wfopen_s(FILE** f, const wchar_t* path, const wchar_t* mode) { *f = _wfopen(path, mode); return *f ? 0 : 2; }
FILE* _fsopen(const char* path, const char* mode, int share);
#define _SH_DENYNO 0x40
#define _SH_DENYWR 0x20
inline errno_t localtime_s(tm* out, const time_t* t) { return localtime_r(t, out) ? 0 : 22; }
inline errno_t gmtime_s(tm* out, const time_t* t) { return gmtime_r(t, out) ? 0 : 22; }
inline time_t _mkgmtime(tm* t) { return timegm(t); }
inline int _fseeki64(FILE* f, int64_t off, int whence) { return fseeko(f, static_cast<off_t>(off), whence); }
inline int64_t _ftelli64(FILE* f) { return ftello(f); }
inline unsigned long long _strtoui64(const char* s, char** e, int base) { return strtoull(s, e, base); }
inline long long _strtoi64(const char* s, char** e, int base) { return strtoll(s, e, base); }
inline void* _aligned_malloc(size_t n, size_t align) {
    void* p = nullptr;
    return posix_memalign(&p, align < sizeof(void*) ? sizeof(void*) : align, n ? n : 1) ? nullptr : p;
}
inline void _aligned_free(void* p) { free(p); }
inline unsigned long _byteswap_ulong(uint32_t v) { return __builtin_bswap32(v); }
inline uint64_t _byteswap_uint64(uint64_t v) { return __builtin_bswap64(v); }
[[noreturn]] inline void __fastfail(unsigned) { __builtin_trap(); }
#if !__has_builtin(__debugbreak)
inline void __debugbreak() { __asm__ volatile("int3"); }
#endif
using _purecall_handler = void (*)();
using _invalid_parameter_handler = void (*)(const wchar_t*, const wchar_t*, const wchar_t*, unsigned, uintptr_t);
inline _purecall_handler _set_purecall_handler(_purecall_handler) { return nullptr; }
inline _invalid_parameter_handler _set_invalid_parameter_handler(_invalid_parameter_handler) { return nullptr; }
