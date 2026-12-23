// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <x86intrin.h>
inline void __cpuidex(int out[4], int leaf, int sub) {
    __asm__ volatile("cpuid" : "=a"(out[0]), "=b"(out[1]), "=c"(out[2]), "=d"(out[3]) : "a"(leaf), "c"(sub));
}
inline void __cpuid(int out[4], int leaf) { __cpuidex(out, leaf, 0); }
#define _ReturnAddress() __builtin_return_address(0)
#define _AddressOfReturnAddress() (static_cast<void*>(static_cast<void**>(__builtin_frame_address(0)) + 1))
#define _ReadWriteBarrier() __asm__ volatile("" ::: "memory")
