// SPDX-License-Identifier: GPL-3.0-or-later
// The part of the Win32 API that the runtime uses, for systems without Windows (Linux as the test host, PlayStation 5 as the target).
// Written for this project from the public API documentation; it is not a general Win32 implementation. What a function does not
// support it refuses with an error, so the runtime takes the path it has for a failed call. See ../README.md.
#pragma once
#ifdef _WIN32
#error "runtime/compat/win32 is for builds without Windows"
#endif
#include <csetjmp>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <ctime>
#include "nxwin_crt.h"

// ---- types ----
using BOOL = int;
using BOOLEAN = unsigned char;
using BYTE = unsigned char;
using CHAR = char;
using UCHAR = unsigned char;
using WCHAR = wchar_t;             // 32 bits here: the W functions take UTF-32 and convert to UTF-8
using SHORT = short;
using USHORT = unsigned short;
using WORD = unsigned short;
using INT = int;
using UINT = unsigned int;
using UINT32 = uint32_t;
using UINT64 = uint64_t;
using INT32 = int32_t;
using INT64 = int64_t;
using LONG = int32_t;
using ULONG = uint32_t;
using DWORD = uint32_t;
using LONGLONG = long long;
using ULONGLONG = unsigned long long;
using LONG64 = long long;
using DWORD64 = uint64_t;
using ULONG64 = uint64_t;
using DWORDLONG = unsigned long long;
using LONG_PTR = intptr_t;
using ULONG_PTR = uintptr_t;
using DWORD_PTR = uintptr_t;
using INT_PTR = intptr_t;
using UINT_PTR = uintptr_t;
using SIZE_T = size_t;
using KAFFINITY = uint64_t;
using PVOID = void*;
using LPVOID = void*;
using LPCVOID = const void*;
using LPSTR = char*;
using LPCSTR = const char*;
using LPWSTR = wchar_t*;
using LPCWSTR = const wchar_t*;
using PWSTR = wchar_t*;
using LPDWORD = DWORD*;
using PDWORD = DWORD*;
using PULONG = ULONG*;
using PULONG64 = ULONG64*;
using PCWSTR = const wchar_t*;
using PCSTR = const char*;
using LPBOOL = BOOL*;
using HANDLE = void*;
using HRESULT = int32_t;
using NTSTATUS = int32_t;
struct HINSTANCE__;
using HINSTANCE = HINSTANCE__*;
using HMODULE = HINSTANCE;
struct HWND__;
using HWND = HWND__*;
struct HKEY__;
using HKEY = HKEY__*;
using FARPROC = intptr_t (*)();
using LCID = DWORD;
using LANGID = WORD;
#define LANG_CHINESE 0x04
#define LANG_GERMAN 0x07
#define LANG_ENGLISH 0x09
#define LANG_SPANISH 0x0a
#define LANG_FRENCH 0x0c
#define LANG_ITALIAN 0x10
#define LANG_JAPANESE 0x11
#define LANG_KOREAN 0x12
#define LANG_DUTCH 0x13
#define LANG_PORTUGUESE 0x16
#define LANG_RUSSIAN 0x19
#define SUBLANG_CHINESE_TRADITIONAL 1
#define SUBLANG_CHINESE_HONGKONG 3
#define SUBLANG_CHINESE_MACAU 5
#define SUBLANG_ENGLISH_US 1
#define SUBLANG_ENGLISH_CAN 4
#define SUBLANG_FRENCH_CANADIAN 3
#define SUBLANG_SPANISH 1
#define SUBLANG_SPANISH_MODERN 3
#define SUBLANG_PORTUGUESE_BRAZILIAN 1
union LARGE_INTEGER { struct { DWORD LowPart; LONG HighPart; }; struct { DWORD LowPart; LONG HighPart; } u; LONGLONG QuadPart; };
union ULARGE_INTEGER { struct { DWORD LowPart; DWORD HighPart; }; struct { DWORD LowPart; DWORD HighPart; } u; ULONGLONG QuadPart; };
struct FILETIME { DWORD dwLowDateTime, dwHighDateTime; };
struct GUID { uint32_t Data1; uint16_t Data2, Data3; uint8_t Data4[8]; };

#ifndef TRUE
#define TRUE 1
#define FALSE 0
#endif
#define WINAPI
#define CALLBACK
#define NTAPI
#define APIENTRY
#define MAX_PATH 260
#define MAXDWORD 0xffffffffu
#define INVALID_HANDLE_VALUE (reinterpret_cast<HANDLE>(static_cast<intptr_t>(-1)))
#define INFINITE 0xffffffffu
#define SUCCEEDED(hr) (static_cast<HRESULT>(hr) >= 0)
#define FAILED(hr) (static_cast<HRESULT>(hr) < 0)
#define S_OK 0
#define S_FALSE 1
#define E_FAIL static_cast<HRESULT>(0x80004005)
#define E_NOTIMPL static_cast<HRESULT>(0x80004001)
#define UNREFERENCED_PARAMETER(x) (void)(x)
#define LOWORD(v) static_cast<WORD>(static_cast<uintptr_t>(v) & 0xffff)
#define HIWORD(v) static_cast<WORD>((static_cast<uintptr_t>(v) >> 16) & 0xffff)
#define LOBYTE(v) static_cast<BYTE>(static_cast<uintptr_t>(v) & 0xff)
#define HIBYTE(v) static_cast<BYTE>((static_cast<uintptr_t>(v) >> 8) & 0xff)
#define PRIMARYLANGID(l) static_cast<WORD>((l) & 0x3ff)
#define SUBLANGID(l) static_cast<WORD>((l) >> 10)

// ---- errors ----
#define ERROR_SUCCESS 0u
#define ERROR_INVALID_FUNCTION 1u
#define ERROR_FILE_NOT_FOUND 2u
#define ERROR_PATH_NOT_FOUND 3u
#define ERROR_ACCESS_DENIED 5u
#define ERROR_INVALID_HANDLE 6u
#define ERROR_NOT_ENOUGH_MEMORY 8u
#define ERROR_NO_MORE_FILES 18u
#define ERROR_SHARING_VIOLATION 32u
#define ERROR_LOCK_VIOLATION 33u
#define ERROR_HANDLE_EOF 38u
#define ERROR_NOT_SUPPORTED 50u
#define ERROR_FILE_EXISTS 80u
#define ERROR_INVALID_PARAMETER 87u
#define ERROR_CALL_NOT_IMPLEMENTED 120u
#define ERROR_DISK_FULL 112u
#define ERROR_INSUFFICIENT_BUFFER 122u
#define ERROR_MOD_NOT_FOUND 126u
#define ERROR_PROC_NOT_FOUND 127u
#define ERROR_DIR_NOT_EMPTY 145u
#define ERROR_ALREADY_EXISTS 183u
#define ERROR_INVALID_ADDRESS 487u
#define ERROR_NOACCESS 998u
#define ERROR_COMMITMENT_LIMIT 1455u
#define ERROR_COMMITMENT_MINIMUM 635u
#define ERROR_TIMEOUT 1460u
DWORD GetLastError();
void SetLastError(DWORD e);

// ---- objects ----
#define DUPLICATE_SAME_ACCESS 2u
#define WAIT_OBJECT_0 0u
#define WAIT_ABANDONED 0x80u
#define WAIT_TIMEOUT 258u
#define WAIT_FAILED 0xffffffffu
#define SYNCHRONIZE 0x100000u
#define STANDARD_RIGHTS_REQUIRED 0xf0000u
struct SECURITY_ATTRIBUTES { DWORD nLength; LPVOID lpSecurityDescriptor; BOOL bInheritHandle; };
using LPSECURITY_ATTRIBUTES = SECURITY_ATTRIBUTES*;
BOOL CloseHandle(HANDLE h);
BOOL DuplicateHandle(HANDLE src_proc, HANDLE src, HANDLE dst_proc, HANDLE* dst, DWORD access, BOOL inherit, DWORD options);
DWORD WaitForSingleObject(HANDLE h, DWORD ms);
DWORD WaitForMultipleObjects(DWORD n, const HANDLE* h, BOOL all, DWORD ms);     // all of them only: FALSE is refused
HANDLE CreateEventA(LPSECURITY_ATTRIBUTES, BOOL manual, BOOL initial, LPCSTR name);
HANDLE CreateEventW(LPSECURITY_ATTRIBUTES, BOOL manual, BOOL initial, LPCWSTR name);
BOOL SetEvent(HANDLE h);
BOOL ResetEvent(HANDLE h);
HANDLE CreateMutexA(LPSECURITY_ATTRIBUTES, BOOL owned, LPCSTR name);
HANDLE CreateMutexW(LPSECURITY_ATTRIBUTES, BOOL owned, LPCWSTR name);
BOOL ReleaseMutex(HANDLE h);
#define CREATE_WAITABLE_TIMER_MANUAL_RESET 1u
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 2u
#define TIMER_ALL_ACCESS 0x1f0003u
#define TIMER_MODIFY_STATE 2u
using PTIMERAPCROUTINE = void (*)(LPVOID, DWORD, DWORD);
struct REASON_CONTEXT;
HANDLE CreateWaitableTimerExW(LPSECURITY_ATTRIBUTES, LPCWSTR name, DWORD flags, DWORD access);
BOOL SetWaitableTimer(HANDLE h, const LARGE_INTEGER* due, LONG period_ms, PTIMERAPCROUTINE, LPVOID, BOOL resume);
BOOL SetWaitableTimerEx(HANDLE h, const LARGE_INTEGER* due, LONG period_ms, PTIMERAPCROUTINE, LPVOID, REASON_CONTEXT*, ULONG tolerable);

// ---- slim locks, condition variables, WaitOnAddress ----
struct SRWLOCK { uintptr_t Ptr; };
using PSRWLOCK = SRWLOCK*;
struct CONDITION_VARIABLE { uintptr_t Ptr; };
using PCONDITION_VARIABLE = CONDITION_VARIABLE*;
#define SRWLOCK_INIT {0}
#define CONDITION_VARIABLE_INIT {0}
#define CONDITION_VARIABLE_LOCKMODE_SHARED 1u
inline void InitializeSRWLock(SRWLOCK* l) { l->Ptr = 0; }
inline void InitializeConditionVariable(CONDITION_VARIABLE* c) { c->Ptr = 0; }
void AcquireSRWLockExclusive(SRWLOCK*);
void ReleaseSRWLockExclusive(SRWLOCK*);
BOOLEAN TryAcquireSRWLockExclusive(SRWLOCK*);
void AcquireSRWLockShared(SRWLOCK*);
void ReleaseSRWLockShared(SRWLOCK*);
BOOLEAN TryAcquireSRWLockShared(SRWLOCK*);
BOOL SleepConditionVariableSRW(CONDITION_VARIABLE*, SRWLOCK*, DWORD ms, ULONG flags);
void WakeConditionVariable(CONDITION_VARIABLE*);
void WakeAllConditionVariable(CONDITION_VARIABLE*);
BOOL WaitOnAddress(volatile void* addr, void* compare, SIZE_T size, DWORD ms);
void WakeByAddressSingle(void* addr);
void WakeByAddressAll(void* addr);

// ---- threads and processes ----
using LPTHREAD_START_ROUTINE = DWORD (*)(LPVOID);
#define CREATE_SUSPENDED 4u
#define STACK_SIZE_PARAM_IS_A_RESERVATION 0x10000u
#define THREAD_TERMINATE 1u
#define THREAD_SUSPEND_RESUME 2u
#define THREAD_GET_CONTEXT 8u
#define THREAD_SET_INFORMATION 0x20u
#define THREAD_QUERY_INFORMATION 0x40u
#define THREAD_SET_LIMITED_INFORMATION 0x400u
#define THREAD_QUERY_LIMITED_INFORMATION 0x800u
#define THREAD_ALL_ACCESS 0x1fffffu
#define PROCESS_QUERY_INFORMATION 0x400u
#define PROCESS_QUERY_LIMITED_INFORMATION 0x1000u
#define PROCESS_VM_READ 0x10u
#define THREAD_PRIORITY_IDLE (-15)
#define THREAD_PRIORITY_LOWEST (-2)
#define THREAD_PRIORITY_BELOW_NORMAL (-1)
#define THREAD_PRIORITY_NORMAL 0
#define THREAD_PRIORITY_ABOVE_NORMAL 1
#define THREAD_PRIORITY_HIGHEST 2
#define THREAD_PRIORITY_TIME_CRITICAL 15
#define THREAD_PRIORITY_ERROR_RETURN 0x7fffffff
#define THREAD_MODE_BACKGROUND_BEGIN 0x10000
#define THREAD_MODE_BACKGROUND_END 0x20000
#define IDLE_PRIORITY_CLASS 0x40u
#define BELOW_NORMAL_PRIORITY_CLASS 0x4000u
#define NORMAL_PRIORITY_CLASS 0x20u
#define ABOVE_NORMAL_PRIORITY_CLASS 0x8000u
#define HIGH_PRIORITY_CLASS 0x80u
#define REALTIME_PRIORITY_CLASS 0x100u
HANDLE CreateThread(LPSECURITY_ATTRIBUTES, SIZE_T stack, LPTHREAD_START_ROUTINE fn, LPVOID arg, DWORD flags, LPDWORD tid);
[[noreturn]] void ExitThread(DWORD code);
[[noreturn]] void ExitProcess(UINT code);
BOOL TerminateProcess(HANDLE h, UINT code);
BOOL TerminateThread(HANDLE h, DWORD code);
BOOL GetExitCodeThread(HANDLE h, LPDWORD code);
DWORD ResumeThread(HANDLE h);
DWORD SuspendThread(HANDLE h);
HANDLE OpenThread(DWORD access, BOOL inherit, DWORD tid);
HANDLE OpenProcess(DWORD access, BOOL inherit, DWORD pid);
HANDLE GetCurrentThread();
HANDLE GetCurrentProcess();
DWORD GetCurrentThreadId();
DWORD GetThreadId(HANDLE h);
DWORD GetCurrentProcessId();
BOOL SetThreadPriority(HANDLE h, int prio);
int GetThreadPriority(HANDLE h);
BOOL SetThreadPriorityBoost(HANDLE h, BOOL disable);
BOOL SetPriorityClass(HANDLE h, DWORD cls);
DWORD GetPriorityClass(HANDLE h);
DWORD_PTR SetThreadAffinityMask(HANDLE h, DWORD_PTR mask);
BOOL GetProcessAffinityMask(HANDLE h, DWORD_PTR* proc, DWORD_PTR* sys);
struct PROCESSOR_NUMBER { WORD Group; BYTE Number; BYTE Reserved; };
using PPROCESSOR_NUMBER = PROCESSOR_NUMBER*;
struct GROUP_AFFINITY { KAFFINITY Mask; WORD Group; WORD Reserved[3]; };
BOOL GetThreadGroupAffinity(HANDLE h, GROUP_AFFINITY* ga);
BOOL SetThreadIdealProcessorEx(HANDLE h, PROCESSOR_NUMBER* pn, PROCESSOR_NUMBER* old);
BOOL GetThreadIdealProcessorEx(HANDLE h, PROCESSOR_NUMBER* pn);
void GetCurrentProcessorNumberEx(PROCESSOR_NUMBER* pn);
DWORD GetCurrentProcessorNumber();
HRESULT SetThreadDescription(HANDLE h, LPCWSTR name);
BOOL SetThreadStackGuarantee(ULONG* bytes);
enum THREAD_INFORMATION_CLASS { ThreadMemoryPriority, ThreadAbsoluteCpuPriority, ThreadDynamicCodePolicy, ThreadPowerThrottling };
struct THREAD_POWER_THROTTLING_STATE { ULONG Version, ControlMask, StateMask; };
#define THREAD_POWER_THROTTLING_CURRENT_VERSION 1u
#define THREAD_POWER_THROTTLING_EXECUTION_SPEED 1u
struct MEMORY_PRIORITY_INFORMATION { ULONG MemoryPriority; };
BOOL SetThreadInformation(HANDLE h, THREAD_INFORMATION_CLASS c, LPVOID info, DWORD size);
BOOL GetThreadTimes(HANDLE h, FILETIME* created, FILETIME* exited, FILETIME* kernel, FILETIME* user);
BOOL GetProcessTimes(HANDLE h, FILETIME* created, FILETIME* exited, FILETIME* kernel, FILETIME* user);
BOOL GetSystemTimes(FILETIME* idle, FILETIME* kernel, FILETIME* user);
BOOL QueryThreadCycleTime(HANDLE h, ULONG64* cycles);
BOOL GetProcessHandleCount(HANDLE h, DWORD* n);
#define GR_GDIOBJECTS 0u
#define GR_USEROBJECTS 1u
DWORD GetGuiResources(HANDLE h, DWORD flags);
void Sleep(DWORD ms);
BOOL SwitchToThread();
inline void YieldProcessor() { __builtin_ia32_pause(); }
inline void MemoryBarrier() { __atomic_thread_fence(__ATOMIC_SEQ_CST); }

// Child processes: the tests start their own executable again. Linux only, refused elsewhere.
struct STARTUPINFOA { DWORD cb; DWORD dwFlags; HANDLE hStdInput, hStdOutput, hStdError; };
struct PROCESS_INFORMATION { HANDLE hProcess, hThread; DWORD dwProcessId, dwThreadId; };
BOOL CreateProcessA(LPCSTR exe, LPSTR cmdline, LPSECURITY_ATTRIBUTES, LPSECURITY_ATTRIBUTES, BOOL inherit, DWORD flags, LPVOID env, LPCSTR dir,
                    STARTUPINFOA* si, PROCESS_INFORMATION* pi);
BOOL GetExitCodeProcess(HANDLE h, LPDWORD code);

// ---- processors ----
enum LOGICAL_PROCESSOR_RELATIONSHIP { RelationProcessorCore, RelationNumaNode, RelationCache, RelationProcessorPackage, RelationGroup, RelationAll = 0xffff };
enum PROCESSOR_CACHE_TYPE { CacheUnified, CacheInstruction, CacheData, CacheTrace };
struct PROCESSOR_RELATIONSHIP { BYTE Flags, EfficiencyClass, Reserved[20]; WORD GroupCount; GROUP_AFFINITY GroupMask[1]; };
struct CACHE_RELATIONSHIP { BYTE Level, Associativity; WORD LineSize; DWORD CacheSize; PROCESSOR_CACHE_TYPE Type; BYTE Reserved[18]; WORD GroupCount; union { GROUP_AFFINITY GroupMask; GROUP_AFFINITY GroupMasks[1]; }; };
struct SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX {
    LOGICAL_PROCESSOR_RELATIONSHIP Relationship;
    DWORD Size;
    union { PROCESSOR_RELATIONSHIP Processor; CACHE_RELATIONSHIP Cache; };
};
using PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX = SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX*;
BOOL GetLogicalProcessorInformationEx(LOGICAL_PROCESSOR_RELATIONSHIP r, SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX* buf, DWORD* len);
struct SYSTEM_INFO {
    WORD wProcessorArchitecture, wReserved;
    DWORD dwPageSize;
    LPVOID lpMinimumApplicationAddress, lpMaximumApplicationAddress;
    DWORD_PTR dwActiveProcessorMask;
    DWORD dwNumberOfProcessors, dwProcessorType, dwAllocationGranularity;
    WORD wProcessorLevel, wProcessorRevision;
};
void GetSystemInfo(SYSTEM_INFO* si);

// ---- memory ----
#define PAGE_NOACCESS 0x01u
#define PAGE_READONLY 0x02u
#define PAGE_READWRITE 0x04u
#define PAGE_WRITECOPY 0x08u
#define PAGE_EXECUTE 0x10u
#define PAGE_EXECUTE_READ 0x20u
#define PAGE_EXECUTE_READWRITE 0x40u
#define PAGE_EXECUTE_WRITECOPY 0x80u
#define PAGE_GUARD 0x100u
#define PAGE_NOCACHE 0x200u
#define PAGE_WRITECOMBINE 0x400u
#define MEM_COMMIT 0x1000u
#define MEM_RESERVE 0x2000u
#define MEM_DECOMMIT 0x4000u
#define MEM_RELEASE 0x8000u
#define MEM_FREE 0x10000u
#define MEM_PRIVATE 0x20000u
#define MEM_MAPPED 0x40000u
#define MEM_IMAGE 0x1000000u
#define MEM_RESET 0x80000u
#define MEM_TOP_DOWN 0x100000u
#define SEC_COMMIT 0x8000000u
#define SEC_RESERVE 0x4000000u
#define FILE_MAP_WRITE 2u
#define FILE_MAP_READ 4u
#define FILE_MAP_EXECUTE 0x20u
#define FILE_MAP_ALL_ACCESS 0xf001fu
struct MEMORY_BASIC_INFORMATION {
    PVOID BaseAddress, AllocationBase;
    DWORD AllocationProtect;
    WORD PartitionId;
    SIZE_T RegionSize;
    DWORD State, Protect, Type;
};
LPVOID VirtualAlloc(LPVOID addr, SIZE_T size, DWORD type, DWORD protect);
BOOL VirtualFree(LPVOID addr, SIZE_T size, DWORD type);
BOOL VirtualProtect(LPVOID addr, SIZE_T size, DWORD protect, DWORD* old);
SIZE_T VirtualQuery(LPCVOID addr, MEMORY_BASIC_INFORMATION* mbi, SIZE_T size);
HANDLE CreateFileMappingW(HANDLE file, LPSECURITY_ATTRIBUTES, DWORD protect, DWORD size_hi, DWORD size_lo, LPCWSTR name);
LPVOID MapViewOfFile(HANDLE map, DWORD access, DWORD off_hi, DWORD off_lo, SIZE_T size);
LPVOID MapViewOfFileEx(HANDLE map, DWORD access, DWORD off_hi, DWORD off_lo, SIZE_T size, LPVOID at);
BOOL UnmapViewOfFile(LPCVOID view);
BOOL FlushViewOfFile(LPCVOID view, SIZE_T size);
BOOL ReadProcessMemory(HANDLE h, LPCVOID addr, LPVOID buf, SIZE_T size, SIZE_T* got);
BOOL WriteProcessMemory(HANDLE h, LPVOID addr, LPCVOID buf, SIZE_T size, SIZE_T* put);
BOOL IsBadReadPtr(const void* p, UINT_PTR n);
BOOL FlushInstructionCache(HANDLE, LPCVOID, SIZE_T);
struct MEMORYSTATUSEX {
    DWORD dwLength, dwMemoryLoad;
    DWORDLONG ullTotalPhys, ullAvailPhys, ullTotalPageFile, ullAvailPageFile, ullTotalVirtual, ullAvailVirtual, ullAvailExtendedVirtual;
};
BOOL GlobalMemoryStatusEx(MEMORYSTATUSEX* ms);
HANDLE GetProcessHeap();
LPVOID HeapAlloc(HANDLE heap, DWORD flags, SIZE_T size);
BOOL HeapFree(HANDLE heap, DWORD flags, LPVOID p);
#define HEAP_ZERO_MEMORY 8u
HANDLE LocalFree(HANDLE p);

// ---- exceptions ----
#define EXCEPTION_ACCESS_VIOLATION 0xC0000005u
#define EXCEPTION_IN_PAGE_ERROR 0xC0000006u
#define EXCEPTION_GUARD_PAGE 0x80000001u
#define STATUS_GUARD_PAGE_VIOLATION 0x80000001u
#define EXCEPTION_BREAKPOINT 0x80000003u
#define EXCEPTION_SINGLE_STEP 0x80000004u
#define EXCEPTION_ILLEGAL_INSTRUCTION 0xC000001Du
#define EXCEPTION_PRIV_INSTRUCTION 0xC0000096u
#define EXCEPTION_INT_DIVIDE_BY_ZERO 0xC0000094u
#define EXCEPTION_INT_OVERFLOW 0xC0000095u
#define EXCEPTION_FLT_DIVIDE_BY_ZERO 0xC000008Eu
#define EXCEPTION_FLT_INVALID_OPERATION 0xC0000090u
#define EXCEPTION_FLT_OVERFLOW 0xC0000091u
#define EXCEPTION_FLT_UNDERFLOW 0xC0000093u
#define EXCEPTION_FLT_INEXACT_RESULT 0xC000008Fu
#define EXCEPTION_FLT_DENORMAL_OPERAND 0xC000008Du
#define EXCEPTION_FLT_STACK_CHECK 0xC0000092u
#define EXCEPTION_ARRAY_BOUNDS_EXCEEDED 0xC000008Cu
#define EXCEPTION_DATATYPE_MISALIGNMENT 0x80000002u
#define EXCEPTION_NONCONTINUABLE_EXCEPTION 0xC0000025u
#define EXCEPTION_INVALID_DISPOSITION 0xC0000026u
#define EXCEPTION_INVALID_HANDLE 0xC0000008u
#define EXCEPTION_STACK_OVERFLOW 0xC00000FDu
#define EXCEPTION_NONCONTINUABLE 1u
#define EXCEPTION_MAXIMUM_PARAMETERS 15
#define EXCEPTION_CONTINUE_EXECUTION (-1)
#define EXCEPTION_CONTINUE_SEARCH 0
#define EXCEPTION_EXECUTE_HANDLER 1
struct alignas(16) M128A { ULONGLONG Low; LONGLONG High; };
struct alignas(16) CONTEXT {
    DWORD64 P1Home, P2Home, P3Home, P4Home, P5Home, P6Home;
    DWORD ContextFlags, MxCsr;
    WORD SegCs, SegDs, SegEs, SegFs, SegGs, SegSs;
    DWORD EFlags;
    DWORD64 Dr0, Dr1, Dr2, Dr3, Dr6, Dr7;
    DWORD64 Rax, Rcx, Rdx, Rbx, Rsp, Rbp, Rsi, Rdi, R8, R9, R10, R11, R12, R13, R14, R15, Rip;
    M128A Xmm0, Xmm1, Xmm2, Xmm3, Xmm4, Xmm5, Xmm6, Xmm7, Xmm8, Xmm9, Xmm10, Xmm11, Xmm12, Xmm13, Xmm14, Xmm15;
};
using PCONTEXT = CONTEXT*;
#define CONTEXT_AMD64 0x100000u
#define CONTEXT_CONTROL (CONTEXT_AMD64 | 1u)
#define CONTEXT_INTEGER (CONTEXT_AMD64 | 2u)
#define CONTEXT_FLOATING_POINT (CONTEXT_AMD64 | 8u)
#define CONTEXT_DEBUG_REGISTERS (CONTEXT_AMD64 | 16u)
#define CONTEXT_FULL (CONTEXT_CONTROL | CONTEXT_INTEGER | CONTEXT_FLOATING_POINT)
#define CONTEXT_ALL (CONTEXT_FULL | CONTEXT_DEBUG_REGISTERS)
struct EXCEPTION_RECORD {
    DWORD ExceptionCode, ExceptionFlags;
    EXCEPTION_RECORD* ExceptionRecord;
    PVOID ExceptionAddress;
    DWORD NumberParameters;
    ULONG_PTR ExceptionInformation[EXCEPTION_MAXIMUM_PARAMETERS];
};
struct EXCEPTION_POINTERS { EXCEPTION_RECORD* ExceptionRecord; CONTEXT* ContextRecord; };
using PEXCEPTION_POINTERS = EXCEPTION_POINTERS*;
using LPEXCEPTION_POINTERS = EXCEPTION_POINTERS*;
using PVECTORED_EXCEPTION_HANDLER = LONG (*)(EXCEPTION_POINTERS*);
using LPTOP_LEVEL_EXCEPTION_FILTER = LONG (*)(EXCEPTION_POINTERS*);
PVOID AddVectoredExceptionHandler(ULONG first, PVECTORED_EXCEPTION_HANDLER fn);
ULONG RemoveVectoredExceptionHandler(PVOID h);
LPTOP_LEVEL_EXCEPTION_FILTER SetUnhandledExceptionFilter(LPTOP_LEVEL_EXCEPTION_FILTER fn);
void RaiseException(DWORD code, DWORD flags, DWORD n, const ULONG_PTR* args);
void RtlCaptureContext(CONTEXT* ctx);
PVOID RtlPcToFileHeader(PVOID pc, PVOID* base);     // the module (executable or library) that holds pc
BOOL GetThreadContext(HANDLE h, CONTEXT* ctx);
#define SEM_FAILCRITICALERRORS 1u
#define SEM_NOGPFAULTERRORBOX 2u
#define SEM_NOOPENFILEERRORBOX 0x8000u
inline UINT SetErrorMode(UINT) { return 0; }
inline BOOL IsDebuggerPresent() { return FALSE; }
void OutputDebugStringA(LPCSTR s);

// __try / __except, for hardware faults inside the block (what the runtime uses it for). A fault that no vectored handler takes jumps
// back to the block's start with setjmp's value set, the filter runs, and the handler block follows. As with setjmp, a local changed
// inside the block and read after it has to be volatile. C++ objects made inside the block are not destroyed.
namespace nxwin {
struct Guard {
    Guard* prev;
    jmp_buf env;
    EXCEPTION_RECORD rec;
    CONTEXT ctx;
    EXCEPTION_POINTERS ep;
    Guard();
    ~Guard();
    Guard(const Guard&) = delete;
};
EXCEPTION_POINTERS* guard_info();      // the fault the current filter looks at
bool guard_filter(int disposition);    // true: run the handler block
}
#define __try if (::nxwin::Guard nxwin_guard; _setjmp(nxwin_guard.env) == 0)
#define __except(...) else if (::nxwin::guard_filter((__VA_ARGS__)))
#define GetExceptionInformation() (::nxwin::guard_info())
#define GetExceptionCode() (::nxwin::guard_info()->ExceptionRecord->ExceptionCode)
#define __declspec(x) NXWIN_DECLSPEC_##x
#define NXWIN_DECLSPEC_noinline __attribute__((noinline))
#define NXWIN_DECLSPEC_noreturn __attribute__((noreturn))
#define NXWIN_DECLSPEC_dllexport __attribute__((visibility("default")))
#define NXWIN_DECLSPEC_dllimport
#define NXWIN_DECLSPEC_thread thread_local

// ---- modules ----
#define GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS 4u
#define GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT 2u
#define GET_MODULE_HANDLE_EX_FLAG_PIN 1u
#define LOAD_WITH_ALTERED_SEARCH_PATH 8u
#define LOAD_LIBRARY_SEARCH_SYSTEM32 0x800u
#define LOAD_LIBRARY_SEARCH_DEFAULT_DIRS 0x1000u
#define LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR 0x100u
#define DONT_RESOLVE_DLL_REFERENCES 1u
#define LOAD_LIBRARY_AS_DATAFILE 2u
HMODULE GetModuleHandleA(LPCSTR name);
HMODULE GetModuleHandleW(LPCWSTR name);
BOOL GetModuleHandleExA(DWORD flags, LPCSTR name, HMODULE* out);
BOOL GetModuleHandleExW(DWORD flags, LPCWSTR name, HMODULE* out);
DWORD GetModuleFileNameA(HMODULE m, LPSTR buf, DWORD n);
DWORD GetModuleFileNameW(HMODULE m, LPWSTR buf, DWORD n);
HMODULE LoadLibraryA(LPCSTR path);
HMODULE LoadLibraryW(LPCWSTR path);
HMODULE LoadLibraryExW(LPCWSTR path, HANDLE, DWORD flags);
BOOL FreeLibrary(HMODULE m);
FARPROC GetProcAddress(HMODULE m, LPCSTR name);

// ---- time ----
BOOL QueryPerformanceCounter(LARGE_INTEGER* v);
BOOL QueryPerformanceFrequency(LARGE_INTEGER* v);
ULONGLONG GetTickCount64();
inline DWORD GetTickCount() { return static_cast<DWORD>(GetTickCount64()); }
void GetSystemTimeAsFileTime(FILETIME* ft);
void GetSystemTimePreciseAsFileTime(FILETIME* ft);
struct SYSTEMTIME { WORD wYear, wMonth, wDayOfWeek, wDay, wHour, wMinute, wSecond, wMilliseconds; };
void GetLocalTime(SYSTEMTIME* st);
void GetSystemTime(SYSTEMTIME* st);
#define TIME_ZONE_ID_INVALID 0xffffffffu
#define TIME_ZONE_ID_UNKNOWN 0u
struct TIME_ZONE_INFORMATION { LONG Bias; WCHAR StandardName[32]; SYSTEMTIME StandardDate; LONG StandardBias; WCHAR DaylightName[32]; SYSTEMTIME DaylightDate; LONG DaylightBias; };
struct DYNAMIC_TIME_ZONE_INFORMATION : TIME_ZONE_INFORMATION { WCHAR TimeZoneKeyName[128]; BOOLEAN DynamicDaylightTimeDisabled; };
DWORD GetDynamicTimeZoneInformation(DYNAMIC_TIME_ZONE_INFORMATION* tz);
BOOL GetTimeZoneInformationForYear(USHORT year, DYNAMIC_TIME_ZONE_INFORMATION* dtz, TIME_ZONE_INFORMATION* tz);

// ---- files ----
#define GENERIC_READ 0x80000000u
#define GENERIC_WRITE 0x40000000u
#define FILE_READ_ATTRIBUTES 0x80u
#define FILE_APPEND_DATA 4u
#define DELETE 0x10000u
#define FILE_SHARE_READ 1u
#define FILE_SHARE_WRITE 2u
#define FILE_SHARE_DELETE 4u
#define CREATE_NEW 1u
#define CREATE_ALWAYS 2u
#define OPEN_EXISTING 3u
#define OPEN_ALWAYS 4u
#define TRUNCATE_EXISTING 5u
#define FILE_ATTRIBUTE_READONLY 1u
#define FILE_ATTRIBUTE_HIDDEN 2u
#define FILE_ATTRIBUTE_SYSTEM 4u
#define FILE_ATTRIBUTE_DIRECTORY 0x10u
#define FILE_ATTRIBUTE_ARCHIVE 0x20u
#define FILE_ATTRIBUTE_DEVICE 0x40u
#define IO_REPARSE_TAG_MOUNT_POINT 0xA0000003u
#define IO_REPARSE_TAG_SYMLINK 0xA000000Cu
#define FILE_ATTRIBUTE_NORMAL 0x80u
#define FILE_ATTRIBUTE_TEMPORARY 0x100u
#define FILE_ATTRIBUTE_REPARSE_POINT 0x400u
#define FILE_FLAG_WRITE_THROUGH 0x80000000u
#define FILE_FLAG_OVERLAPPED 0x40000000u
#define FILE_FLAG_NO_BUFFERING 0x20000000u
#define FILE_FLAG_RANDOM_ACCESS 0x10000000u
#define FILE_FLAG_SEQUENTIAL_SCAN 0x08000000u
#define FILE_FLAG_DELETE_ON_CLOSE 0x04000000u
#define FILE_FLAG_BACKUP_SEMANTICS 0x02000000u
#define INVALID_FILE_ATTRIBUTES 0xffffffffu
#define INVALID_FILE_SIZE 0xffffffffu
#define FILE_BEGIN 0u
#define FILE_CURRENT 1u
#define FILE_END 2u
#define MOVEFILE_REPLACE_EXISTING 1u
#define MOVEFILE_COPY_ALLOWED 2u
#define MOVEFILE_WRITE_THROUGH 8u
#define STD_INPUT_HANDLE static_cast<DWORD>(-10)
#define STD_OUTPUT_HANDLE static_cast<DWORD>(-11)
#define STD_ERROR_HANDLE static_cast<DWORD>(-12)
struct OVERLAPPED {
    ULONG_PTR Internal, InternalHigh;
    union { struct { DWORD Offset, OffsetHigh; }; PVOID Pointer; };
    HANDLE hEvent;
};
struct WIN32_FILE_ATTRIBUTE_DATA { DWORD dwFileAttributes; FILETIME ftCreationTime, ftLastAccessTime, ftLastWriteTime; DWORD nFileSizeHigh, nFileSizeLow; };
struct BY_HANDLE_FILE_INFORMATION {
    DWORD dwFileAttributes;
    FILETIME ftCreationTime, ftLastAccessTime, ftLastWriteTime;
    DWORD dwVolumeSerialNumber, nFileSizeHigh, nFileSizeLow, nNumberOfLinks, nFileIndexHigh, nFileIndexLow;
};
struct WIN32_FIND_DATAW {
    DWORD dwFileAttributes;
    FILETIME ftCreationTime, ftLastAccessTime, ftLastWriteTime;
    DWORD nFileSizeHigh, nFileSizeLow, dwReserved0, dwReserved1;
    WCHAR cFileName[MAX_PATH], cAlternateFileName[14];
};
enum GET_FILEEX_INFO_LEVELS { GetFileExInfoStandard };
enum FINDEX_INFO_LEVELS { FindExInfoStandard, FindExInfoBasic };
enum FINDEX_SEARCH_OPS { FindExSearchNameMatch };
#define FIND_FIRST_EX_LARGE_FETCH 2u
HANDLE CreateFileA(LPCSTR path, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES, DWORD disposition, DWORD flags, HANDLE tmpl);
HANDLE CreateFileW(LPCWSTR path, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES, DWORD disposition, DWORD flags, HANDLE tmpl);
BOOL ReadFile(HANDLE h, LPVOID buf, DWORD n, LPDWORD got, OVERLAPPED* ov);
BOOL WriteFile(HANDLE h, LPCVOID buf, DWORD n, LPDWORD put, OVERLAPPED* ov);
BOOL FlushFileBuffers(HANDLE h);
BOOL GetFileSizeEx(HANDLE h, LARGE_INTEGER* size);
BOOL SetFilePointerEx(HANDLE h, LARGE_INTEGER to, LARGE_INTEGER* now, DWORD method);
DWORD SetFilePointer(HANDLE h, LONG to, LONG* to_high, DWORD method);
BOOL SetEndOfFile(HANDLE h);
BOOL GetFileInformationByHandle(HANDLE h, BY_HANDLE_FILE_INFORMATION* info);
DWORD GetFileAttributesA(LPCSTR path);
DWORD GetFileAttributesW(LPCWSTR path);
BOOL GetFileAttributesExA(LPCSTR path, GET_FILEEX_INFO_LEVELS, LPVOID data);
BOOL GetFileAttributesExW(LPCWSTR path, GET_FILEEX_INFO_LEVELS, LPVOID data);
BOOL DeleteFileA(LPCSTR path);
BOOL DeleteFileW(LPCWSTR path);
BOOL CopyFileA(LPCSTR from, LPCSTR to, BOOL fail_if_exists);
BOOL MoveFileExA(LPCSTR from, LPCSTR to, DWORD flags);
BOOL MoveFileExW(LPCWSTR from, LPCWSTR to, DWORD flags);
BOOL CreateDirectoryA(LPCSTR path, LPSECURITY_ATTRIBUTES);
BOOL CreateDirectoryW(LPCWSTR path, LPSECURITY_ATTRIBUTES);
BOOL RemoveDirectoryA(LPCSTR path);
BOOL RemoveDirectoryW(LPCWSTR path);
HANDLE FindFirstFileExW(LPCWSTR pattern, FINDEX_INFO_LEVELS, LPVOID data, FINDEX_SEARCH_OPS, LPVOID, DWORD flags);
HANDLE FindFirstFileW(LPCWSTR pattern, WIN32_FIND_DATAW* data);
BOOL FindNextFileW(HANDLE h, WIN32_FIND_DATAW* data);
BOOL FindClose(HANDLE h);
DWORD GetFullPathNameA(LPCSTR path, DWORD n, LPSTR buf, LPSTR* file);
DWORD GetCurrentDirectoryA(DWORD n, LPSTR buf);
DWORD GetCurrentDirectoryW(DWORD n, LPWSTR buf);
DWORD GetTempPathA(DWORD n, LPSTR buf);
DWORD GetTempPathW(DWORD n, LPWSTR buf);
UINT GetTempFileNameA(LPCSTR dir, LPCSTR prefix, UINT unique, LPSTR buf);
HANDLE GetStdHandle(DWORD which);

// std::filesystem::path::c_str() is a char string here (UTF-8), wchar_t on Windows: the W functions that take a path take both.
HANDLE CreateFileW(LPCSTR path, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES, DWORD disposition, DWORD flags, HANDLE tmpl);
DWORD GetFileAttributesW(LPCSTR path);
BOOL GetFileAttributesExW(LPCSTR path, GET_FILEEX_INFO_LEVELS, LPVOID data);
BOOL DeleteFileW(LPCSTR path);
BOOL MoveFileExW(LPCSTR from, LPCSTR to, DWORD flags);
HMODULE LoadLibraryW(LPCSTR path);
HMODULE LoadLibraryExW(LPCSTR path, HANDLE, DWORD flags);

// ---- strings, environment, locale, registry, user interface ----
#define CP_ACP 0u
#define CP_UTF8 65001u
#define MB_ERR_INVALID_CHARS 8u
#define WC_ERR_INVALID_CHARS 0x80u
int MultiByteToWideChar(UINT cp, DWORD flags, LPCSTR s, int n, LPWSTR out, int cap);
int WideCharToMultiByte(UINT cp, DWORD flags, LPCWSTR s, int n, LPSTR out, int cap, LPCSTR def, LPBOOL used);
DWORD GetEnvironmentVariableA(LPCSTR name, LPSTR buf, DWORD n);
DWORD GetEnvironmentVariableW(LPCWSTR name, LPWSTR buf, DWORD n);
BOOL SetEnvironmentVariableA(LPCSTR name, LPCSTR value);
BOOL SetEnvironmentVariableW(LPCWSTR name, LPCWSTR value);
DWORD GetPrivateProfileStringA(LPCSTR section, LPCSTR key, LPCSTR def, LPSTR buf, DWORD n, LPCSTR file);
LANGID GetUserDefaultUILanguage();
int LCIDToLocaleName(LCID id, LPWSTR buf, int n, DWORD flags);
#define LOCALE_NAME_MAX_LENGTH 85
#define HKEY_LOCAL_MACHINE reinterpret_cast<HKEY>(static_cast<uintptr_t>(0x80000002u))
#define HKEY_CURRENT_USER reinterpret_cast<HKEY>(static_cast<uintptr_t>(0x80000001u))
#define RRF_RT_REG_SZ 2u
#define RRF_RT_REG_DWORD 0x10u
LONG RegGetValueA(HKEY, LPCSTR, LPCSTR, DWORD, LPDWORD, PVOID, LPDWORD);
LONG RegGetValueW(HKEY, LPCWSTR, LPCWSTR, DWORD, LPDWORD, PVOID, LPDWORD);
#define MB_OK 0u
#define MB_ICONERROR 0x10u
#define MB_ICONWARNING 0x30u
#define MB_ICONINFORMATION 0x40u
#define MB_SETFOREGROUND 0x10000u
#define MB_TOPMOST 0x40000u
#define MB_TASKMODAL 0x2000u
int MessageBoxA(HWND, LPCSTR text, LPCSTR title, UINT flags);
int MessageBoxW(HWND, LPCWSTR text, LPCWSTR title, UINT flags);

// ---- interlocked ----
template <class T> inline T InterlockedIncrement(volatile T* p) { return __atomic_add_fetch(p, 1, __ATOMIC_SEQ_CST); }
template <class T> inline T InterlockedDecrement(volatile T* p) { return __atomic_sub_fetch(p, 1, __ATOMIC_SEQ_CST); }
template <class T> inline T InterlockedExchange(volatile T* p, T v) { return __atomic_exchange_n(p, v, __ATOMIC_SEQ_CST); }
template <class T> inline T InterlockedExchangeAdd(volatile T* p, T v) { return __atomic_fetch_add(p, v, __ATOMIC_SEQ_CST); }
template <class T> inline T InterlockedCompareExchange(volatile T* p, T v, T cmp) {
    __atomic_compare_exchange_n(p, &cmp, v, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
    return cmp;
}
