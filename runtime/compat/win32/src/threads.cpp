// SPDX-License-Identifier: GPL-3.0-or-later
// Threads over pthreads. A thread's object also exists for threads this layer did not start, from their first use of it.
#include "nxwin.h"
#include <psapi.h>
#include <tlhelp32.h>

#include <sched.h>
#include <signal.h>
#include <sys/resource.h>
#include <sys/time.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <map>

namespace nxwin {
namespace {

constexpr DWORD kStillActive = 259;

struct Thread : Object {
    Monitor m;                                  // guards what follows, except the atomics
    pthread_t pt{};
    DWORD id = 0;
    LPTHREAD_START_ROUTINE fn = nullptr;
    void* arg = nullptr;
    bool ours = false;                          // started by CreateThread
    bool running = false;                       // past the start gate
    bool done = false;
    DWORD code = kStillActive;
    int prio = THREAD_PRIORITY_NORMAL;
    uint64_t mask = 0;                          // 0: never set
    PROCESSOR_NUMBER ideal{};
    std::string name;
    uint64_t stack_low = 0, stack_high = 0;
    uint64_t created_ns = 0, exited_ns = 0, cpu_ns = 0;     // cpu_ns: the total, kept at exit
    std::atomic<int> suspend{0};
    std::atomic<bool> parked{false};            // inside on_suspend_signal, cx valid
    CONTEXT cx{};
    jmp_buf exit_env;
    Thread() : Object(Kind::Thread) {}
    DWORD wait(uint64_t deadline) override {
        m.lock();
        while (!done)
            if (!m.wait_until(deadline)) break;
        const bool got = done;
        m.unlock();
        return got ? WAIT_OBJECT_0 : WAIT_TIMEOUT;
    }
};

thread_local Thread* t_self = nullptr;
thread_local DWORD t_id = 0;
std::atomic<DWORD> g_next_id{1};

pthread_mutex_t g_live_mu = PTHREAD_MUTEX_INITIALIZER;
std::map<DWORD, Thread*>& live() { static auto* m = new std::map<DWORD, Thread*>; return *m; }
void live_add(Thread* t) {
    pthread_mutex_lock(&g_live_mu);
    live()[t->id] = t;
    pthread_mutex_unlock(&g_live_mu);
}

uint64_t wall_100ns() {
    FILETIME ft;
    GetSystemTimePreciseAsFileTime(&ft);
    return uint64_t{ft.dwHighDateTime} << 32 | ft.dwLowDateTime;
}
void put_time(FILETIME* ft, uint64_t v) {
    if (!ft) return;
    ft->dwLowDateTime = static_cast<DWORD>(v);
    ft->dwHighDateTime = static_cast<DWORD>(v >> 32);
}

// The end of a thread: no longer listed, its waiters go on, its own reference goes.
void finish(Thread* t, DWORD code) {
    pthread_mutex_lock(&g_live_mu);
    live().erase(t->id);
    pthread_mutex_unlock(&g_live_mu);
    uint64_t cpu = 0;
    host::thread_cpu_ns(t->pt, true, &cpu);
    t->m.lock();
    t->cpu_ns = cpu;
    t->exited_ns = wall_100ns();
    t->code = code;
    t->done = true;
    pthread_cond_broadcast(&t->m.cv);
    t->m.unlock();
    t_self = nullptr;
    release(t);
}

pthread_key_t g_foreign_key;
void foreign_end(void* p) {
    t_self = static_cast<Thread*>(p);
    finish(t_self, 0);
    fault_thread_teardown();
}

Thread* self() {
    if (t_self) return t_self;
    static const int key_made = pthread_key_create(&g_foreign_key, foreign_end);
    auto* t = new Thread;
    t->pt = pthread_self();
    t->id = GetCurrentThreadId();
    t->running = true;
    t->created_ns = wall_100ns();
    host::thread_stack(t->pt, &t->stack_low, &t->stack_high);
    t_self = t;
    if (key_made == 0) pthread_setspecific(g_foreign_key, t);
    fault_thread_setup();
    live_add(t);
    return t;
}

// The thread of a handle, or this thread for the pseudo handle.
Thread* thread_of(HANDLE h) { return h == GetCurrentThread() ? self() : static_cast<Thread*>(object_of(h, Kind::Thread)); }

void* thread_main(void* p) {
    auto* t = static_cast<Thread*>(p);
    t_self = t;
    t_id = t->id;
    fault_thread_setup();
    host::thread_stack(pthread_self(), &t->stack_low, &t->stack_high);
    t->m.lock();
    while (t->suspend.load() > 0) t->m.wait_until(kForever);
    t->running = true;
    t->m.unlock();
    // ExitThread jumps back here: a thread ends by returning, and no destructor of the frames it leaves runs, as on Windows.
    volatile DWORD code = 0;
    if (_setjmp(t->exit_env) == 0) code = t->fn(t->arg);
    else code = t->code;
    park_thread_released();
    finish(t, code);
    fault_thread_teardown();
    return nullptr;
}

struct Snapshot : Object {
    std::vector<DWORD> ids;
    size_t next = 0;
    Snapshot() : Object(Kind::Snapshot) {}
};

struct TscClock {
    uint64_t tsc = __rdtsc(), ns = now_ns();
};
const TscClock g_tsc0;
double tsc_per_ns() {
    static const double rate = [] {
        while (now_ns() - g_tsc0.ns < 2000000) sched_yield();       // 2 ms are enough for four digits
        return static_cast<double>(__rdtsc() - g_tsc0.tsc) / static_cast<double>(now_ns() - g_tsc0.ns);
    }();
    return rate;
}

bool cpu_time(Thread* t, uint64_t* ns) {
    t->m.lock();
    const bool done = t->done;
    if (done) *ns = t->cpu_ns;
    const bool ok = done || host::thread_cpu_ns(t->pt, t == t_self, ns);
    t->m.unlock();
    return ok;
}

}  // namespace

Object* current_thread_object() { return self(); }

std::vector<DWORD> thread_ids() {
    std::vector<DWORD> v;
    pthread_mutex_lock(&g_live_mu);
    for (const auto& [id, t] : live()) v.push_back(id);
    pthread_mutex_unlock(&g_live_mu);
    return v;
}

uint32_t thread_id_of(pthread_t pt) {
    uint32_t id = 0;
    pthread_mutex_lock(&g_live_mu);
    for (const auto& [i, t] : live())
        if (pthread_equal(t->pt, pt)) id = i;
    pthread_mutex_unlock(&g_live_mu);
    return id;
}

bool thread_stack_bounds(HANDLE thread, uint64_t* low, uint64_t* high) {
    Thread* t = thread_of(thread);
    if (!t || !t->stack_high) return false;
    *low = t->stack_low;
    *high = t->stack_high;
    return true;
}

// Async-signal-safe: atomics and nanosleep.
void on_suspend_signal(const CONTEXT& cx) {
    Thread* t = t_self;
    if (!t) return;
    t->cx = cx;
    t->parked.store(true);
    while (t->suspend.load() > 0) {
        const timespec ts{0, 50000};
        nanosleep(&ts, nullptr);
    }
    t->parked.store(false);
}

}  // namespace nxwin

using namespace nxwin;

HANDLE CreateThread(LPSECURITY_ATTRIBUTES, SIZE_T stack, LPTHREAD_START_ROUTINE fn, LPVOID arg, DWORD flags, LPDWORD tid) {
    self();                                     // the starter is listed too
    auto* t = new Thread;
    t->fn = fn;
    t->arg = arg;
    t->ours = true;
    t->id = g_next_id.fetch_add(1) * 4;
    t->created_ns = wall_100ns();
    if (flags & CREATE_SUSPENDED) t->suspend = 1;
    retain(t);                                  // the thread's own reference
    pthread_attr_t a;
    pthread_attr_init(&a);
    constexpr size_t kDefault = size_t{1} << 20, kExtra = size_t{128} << 10;    // the C library's part comes on top
    const size_t page = host::page();
    pthread_attr_setstacksize(&a, (std::max<size_t>(stack, kDefault) + kExtra + page - 1) & ~(page - 1));
    pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
    live_add(t);
    if (tid) *tid = t->id;
    t->m.lock();                                // the thread waits at its gate until pt is set
    const int e = pthread_create(&t->pt, &a, thread_main, t);
    t->m.unlock();
    pthread_attr_destroy(&a);
    if (e) {
        pthread_mutex_lock(&g_live_mu);
        live().erase(t->id);
        pthread_mutex_unlock(&g_live_mu);
        release(t);
        release(t);
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return nullptr;
    }
    return static_cast<Object*>(t);
}

void ExitThread(DWORD code) {
    Thread* t = self();
    if (t->ours) {
        t->code = code;
        _longjmp(t->exit_env, 1);
    }
    pthread_exit(nullptr);
}
void ExitProcess(UINT code) { host::exit_now(static_cast<int>(code)); }
BOOL TerminateProcess(HANDLE h, UINT code) {
    if (h != GetCurrentProcess()) {
        if (!object_of(h, Kind::Process)) return FALSE;
        host::process_kill(h);
        return TRUE;
    }
    host::exit_now(static_cast<int>(code));
}
BOOL CreateProcessA(LPCSTR exe, LPSTR cmdline, LPSECURITY_ATTRIBUTES, LPSECURITY_ATTRIBUTES, BOOL, DWORD, LPVOID, LPCSTR, STARTUPINFOA*,
                    PROCESS_INFORMATION* pi) {
    std::vector<std::string> args;                          // quotes group, as far as the callers use them
    std::string one;
    bool quoted = false, any = false;
    for (const char* p = cmdline; *p; ++p) {
        if (*p == '"') { quoted = !quoted; any = true; }
        else if (*p == ' ' && !quoted) { if (any) args.push_back(one); one.clear(); any = false; }
        else { one += *p; any = true; }
    }
    if (any) args.push_back(one);
    *pi = {};
    pi->hProcess = args.empty() ? nullptr : host::process_start(exe ? exe : args[0].c_str(), args);
    if (!pi->hProcess) { SetLastError(ERROR_NOT_SUPPORTED); return FALSE; }
    pi->hThread = GetCurrentThread();                       // nothing to do with it but to close it
    return TRUE;
}
BOOL GetExitCodeProcess(HANDLE h, LPDWORD code) { return object_of(h, Kind::Process) && host::process_exit_code(h, code); }
BOOL TerminateThread(HANDLE, DWORD) { SetLastError(ERROR_NOT_SUPPORTED); return FALSE; }

BOOL GetExitCodeThread(HANDLE h, LPDWORD code) {
    Thread* t = thread_of(h);
    if (!t) return FALSE;
    t->m.lock();
    *code = t->done ? t->code : kStillActive;
    t->m.unlock();
    return TRUE;
}

DWORD ResumeThread(HANDLE h) {
    Thread* t = thread_of(h);
    if (!t) return static_cast<DWORD>(-1);
    t->m.lock();
    const int prev = t->suspend.load();
    if (prev > 0) {
        t->suspend.store(prev - 1);
        if (prev == 1) {
            if (t->running) {
                while (t->parked.load()) sched_yield();         // so that a suspend right after starts afresh
            } else {
                pthread_cond_broadcast(&t->m.cv);
            }
        }
    }
    t->m.unlock();
    return static_cast<DWORD>(prev);
}

DWORD SuspendThread(HANDLE h) {
    Thread* t = thread_of(h);
    if (!t) return static_cast<DWORD>(-1);
    if (t == t_self) { SetLastError(ERROR_NOT_SUPPORTED); return static_cast<DWORD>(-1); }
    t->m.lock();
    if (t->done) {
        t->m.unlock();
        SetLastError(ERROR_ACCESS_DENIED);
        return static_cast<DWORD>(-1);
    }
    const int prev = t->suspend.fetch_add(1);
    bool ok = true;
    if (prev == 0 && t->running) {
        ok = pthread_kill(t->pt, SIGUSR2) == 0;
        const uint64_t until = now_ns() + 1000000000ull;
        while (ok && !t->parked.load()) {
            if (now_ns() > until) ok = false;                   // it has the signal blocked, or is stuck in the kernel
            else sched_yield();
        }
        if (!ok) t->suspend.fetch_sub(1);
    }
    t->m.unlock();
    if (!ok) SetLastError(ERROR_ACCESS_DENIED);
    return ok ? static_cast<DWORD>(prev) : static_cast<DWORD>(-1);
}

BOOL GetThreadContext(HANDLE h, CONTEXT* ctx) {
    Thread* t = thread_of(h);
    if (!t) return FALSE;
    if (t == t_self || !t->parked.load()) { SetLastError(ERROR_NOT_SUPPORTED); return FALSE; }
    const DWORD flags = ctx->ContextFlags;
    *ctx = t->cx;
    ctx->ContextFlags = flags;
    return TRUE;
}

HANDLE OpenThread(DWORD, BOOL, DWORD tid) {
    pthread_mutex_lock(&g_live_mu);
    auto it = live().find(tid);
    Thread* t = it == live().end() ? nullptr : it->second;
    if (t) retain(t);                           // listed: its own reference is still there
    pthread_mutex_unlock(&g_live_mu);
    if (!t) SetLastError(ERROR_INVALID_PARAMETER);
    return static_cast<Object*>(t);
}
HANDLE OpenProcess(DWORD, BOOL, DWORD pid) {
    if (pid == GetCurrentProcessId()) return GetCurrentProcess();
    SetLastError(ERROR_INVALID_PARAMETER);
    return nullptr;
}
HANDLE GetCurrentThread() { return reinterpret_cast<HANDLE>(static_cast<intptr_t>(-2)); }
HANDLE GetCurrentProcess() { return reinterpret_cast<HANDLE>(static_cast<intptr_t>(-1)); }
DWORD GetCurrentThreadId() {
    if (!t_id) t_id = g_next_id.fetch_add(1) * 4;
    return t_id;
}
DWORD GetThreadId(HANDLE h) {
    Thread* t = thread_of(h);
    return t ? t->id : 0;
}
DWORD GetCurrentProcessId() {
    static const DWORD pid = static_cast<DWORD>(getpid());
    return pid;
}

BOOL SetThreadPriority(HANDLE h, int prio) {
    Thread* t = thread_of(h);
    if (!t) return FALSE;
    if (prio == THREAD_MODE_BACKGROUND_BEGIN || prio == THREAD_MODE_BACKGROUND_END) return TRUE;
    if (prio != THREAD_PRIORITY_IDLE && prio != THREAD_PRIORITY_TIME_CRITICAL && (prio < THREAD_PRIORITY_LOWEST || prio > THREAD_PRIORITY_HIGHEST)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    t->m.lock();
    t->prio = prio;
    if (!t->done) host::thread_priority(t->pt, prio);
    t->m.unlock();
    return TRUE;
}
int GetThreadPriority(HANDLE h) {
    Thread* t = thread_of(h);
    return t ? t->prio : THREAD_PRIORITY_ERROR_RETURN;
}
BOOL SetThreadPriorityBoost(HANDLE, BOOL) { return TRUE; }
BOOL SetPriorityClass(HANDLE, DWORD) { return TRUE; }
DWORD GetPriorityClass(HANDLE) { return NORMAL_PRIORITY_CLASS; }

DWORD_PTR SetThreadAffinityMask(HANDLE h, DWORD_PTR mask) {
    Thread* t = thread_of(h);
    if (!t) return 0;
    const uint64_t all = host::process_affinity();
    if (!(mask & all)) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }
    t->m.lock();
    const uint64_t old = t->mask ? t->mask : all;
    t->mask = mask & all;
    if (!t->done) host::thread_affinity(t->pt, t->mask);
    t->m.unlock();
    return old;
}
BOOL GetThreadGroupAffinity(HANDLE h, GROUP_AFFINITY* ga) {
    Thread* t = thread_of(h);
    if (!t) return FALSE;
    *ga = {};
    ga->Mask = t->mask ? t->mask : host::process_affinity();
    return TRUE;
}
BOOL GetProcessAffinityMask(HANDLE, DWORD_PTR* proc, DWORD_PTR* sys) {
    *proc = *sys = host::process_affinity();
    return TRUE;
}
BOOL SetThreadIdealProcessorEx(HANDLE h, PROCESSOR_NUMBER* pn, PROCESSOR_NUMBER* old) {     // kept, no effect: only a hint on Windows too
    Thread* t = thread_of(h);
    if (!t) return FALSE;
    if (pn->Group != 0 || pn->Number >= host::processor_count()) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (old) *old = t->ideal;
    t->ideal = *pn;
    return TRUE;
}
BOOL GetThreadIdealProcessorEx(HANDLE h, PROCESSOR_NUMBER* pn) {
    Thread* t = thread_of(h);
    if (!t) return FALSE;
    *pn = t->ideal;
    return TRUE;
}
void GetCurrentProcessorNumberEx(PROCESSOR_NUMBER* pn) { *pn = {0, static_cast<BYTE>(host::current_cpu()), 0}; }
DWORD GetCurrentProcessorNumber() { return static_cast<DWORD>(host::current_cpu()); }

HRESULT SetThreadDescription(HANDLE h, LPCWSTR name) {
    Thread* t = thread_of(h);
    if (!t) return E_FAIL;
    t->m.lock();
    t->name = narrow(name);
    if (!t->done) host::thread_name(t->pt, t->name.c_str());
    t->m.unlock();
    return S_OK;
}
// Reached through GetProcAddress, as on Windows. Freed with LocalFree.
HRESULT GetThreadDescription(HANDLE h, PWSTR* out) {
    Thread* t = thread_of(h);
    if (!t) return E_FAIL;
    t->m.lock();
    const std::wstring w = widen(t->name.c_str());
    t->m.unlock();
    *out = static_cast<PWSTR>(malloc((w.size() + 1) * sizeof(wchar_t)));
    if (!*out) return E_FAIL;
    memcpy(*out, w.c_str(), (w.size() + 1) * sizeof(wchar_t));
    return S_OK;
}
BOOL SetThreadStackGuarantee(ULONG* bytes) { *bytes = 0; return TRUE; }      // the handlers have a stack of their own (fault.cpp)
BOOL SetThreadInformation(HANDLE, THREAD_INFORMATION_CLASS, LPVOID, DWORD) { return TRUE; }

BOOL GetThreadTimes(HANDLE h, FILETIME* created, FILETIME* exited, FILETIME* kernel, FILETIME* user) {
    Thread* t = thread_of(h);
    if (!t) return FALSE;
    uint64_t ns = 0;
    if (!cpu_time(t, &ns)) { SetLastError(ERROR_NOT_SUPPORTED); return FALSE; }
    put_time(created, t->created_ns);
    put_time(exited, t->exited_ns);
    put_time(kernel, 0);
    put_time(user, ns / 100);
    return TRUE;
}
BOOL GetProcessTimes(HANDLE, FILETIME* created, FILETIME* exited, FILETIME* kernel, FILETIME* user) {
    static const uint64_t start = wall_100ns();
    rusage ru{};
    if (getrusage(RUSAGE_SELF, &ru) != 0) { SetLastError(ERROR_NOT_SUPPORTED); return FALSE; }
    const auto ticks = [](const timeval& v) { return static_cast<uint64_t>(v.tv_sec) * 10000000 + static_cast<uint64_t>(v.tv_usec) * 10; };
    put_time(created, start);
    put_time(exited, 0);
    put_time(kernel, ticks(ru.ru_stime));
    put_time(user, ticks(ru.ru_utime));
    return TRUE;
}
BOOL GetSystemTimes(FILETIME*, FILETIME*, FILETIME*) { SetLastError(ERROR_NOT_SUPPORTED); return FALSE; }
BOOL QueryThreadCycleTime(HANDLE h, ULONG64* cycles) {
    Thread* t = thread_of(h);
    uint64_t ns = 0;
    if (!t || !cpu_time(t, &ns)) return FALSE;
    *cycles = static_cast<ULONG64>(static_cast<double>(ns) * tsc_per_ns());
    return TRUE;
}

void Sleep(DWORD ms) {
    if (ms == 0) { sched_yield(); return; }
    if (ms == INFINITE) for (;;) pause();
    const uint64_t until = now_ns() + ms_to_ns(ms);
    for (uint64_t now = now_ns(); now < until; now = now_ns()) {
        const uint64_t left = until - now;
        const timespec ts{static_cast<time_t>(left / 1000000000), static_cast<long>(left % 1000000000)};
        nanosleep(&ts, nullptr);
    }
}
BOOL SwitchToThread() { return sched_yield() == 0; }

HANDLE CreateToolhelp32Snapshot(DWORD flags, DWORD) {
    if (!(flags & TH32CS_SNAPTHREAD)) { SetLastError(ERROR_NOT_SUPPORTED); return INVALID_HANDLE_VALUE; }
    self();
    auto* s = new Snapshot;
    s->ids = thread_ids();
    return static_cast<Object*>(s);
}
BOOL Thread32Next(HANDLE h, THREADENTRY32* e) {
    auto* s = static_cast<Snapshot*>(object_of(h, Kind::Snapshot));
    if (!s) return FALSE;
    if (s->next >= s->ids.size()) { SetLastError(ERROR_NO_MORE_FILES); return FALSE; }
    e->th32ThreadID = s->ids[s->next++];
    e->th32OwnerProcessID = GetCurrentProcessId();
    e->cntUsage = 0;
    e->tpBasePri = 8;
    e->tpDeltaPri = 0;
    e->dwFlags = 0;
    return TRUE;
}
BOOL Thread32First(HANDLE h, THREADENTRY32* e) {
    auto* s = static_cast<Snapshot*>(object_of(h, Kind::Snapshot));
    if (!s) return FALSE;
    s->next = 0;
    return Thread32Next(h, e);
}

BOOL GetLogicalProcessorInformationEx(LOGICAL_PROCESSOR_RELATIONSHIP, SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX*, DWORD*) {
    SetLastError(ERROR_NOT_SUPPORTED);
    return FALSE;
}
void GetSystemInfo(SYSTEM_INFO* si) {
    *si = {};
    si->wProcessorArchitecture = 9;             // PROCESSOR_ARCHITECTURE_AMD64
    si->dwPageSize = 0x1000;                    // what the layer's VirtualAlloc and VirtualProtect take; host_page_size() for the real one
    si->lpMinimumApplicationAddress = reinterpret_cast<void*>(0x10000);
    si->lpMaximumApplicationAddress = reinterpret_cast<void*>(0x7ffffffeffff);
    si->dwActiveProcessorMask = host::process_affinity();
    si->dwNumberOfProcessors = static_cast<DWORD>(host::processor_count());
    si->dwAllocationGranularity = 0x10000;
}
