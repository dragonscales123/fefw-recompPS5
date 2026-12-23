// SPDX-License-Identifier: GPL-3.0-or-later
// Handles, events, mutexes, waitable timers.
#include "nxwin.h"

#include <climits>
#include <map>

namespace nxwin {

DWORD Object::wait(uint64_t) {
    SetLastError(ERROR_INVALID_HANDLE);
    return WAIT_FAILED;
}
void retain(Object* o) { o->refs.fetch_add(1, std::memory_order_relaxed); }
void release(Object* o) {
    if (o->refs.fetch_sub(1, std::memory_order_acq_rel) == 1) delete o;
}
static Object* any_object(HANDLE h) {
    const intptr_t v = reinterpret_cast<intptr_t>(h);
    if (v == 0 || v == -1 || (v & 7)) return nullptr;       // -1, -2: the pseudo handles
    Object* o = static_cast<Object*>(h);
    return o->magic == 0x4e58574f ? o : nullptr;
}
Object* object_of(HANDLE h, Kind k) {
    Object* o = any_object(h);
    if (o && o->kind == k) return o;
    SetLastError(ERROR_INVALID_HANDLE);
    return nullptr;
}

namespace {

struct Event : Object {
    Monitor m;
    const bool manual;
    bool set;
    Event(bool man, bool initial) : Object(Kind::Event), manual(man), set(initial) {}
    DWORD wait(uint64_t deadline) override {
        m.lock();
        while (!set)
            if (!m.wait_until(deadline)) break;
        const bool got = set;
        if (got && !manual) set = false;
        m.unlock();
        return got ? WAIT_OBJECT_0 : WAIT_TIMEOUT;
    }
};

// Named mutexes are shared inside this process only: a console title and a test run are one process.
struct Mutex;
pthread_mutex_t g_names_mu = PTHREAD_MUTEX_INITIALIZER;
std::map<std::string, Mutex*>& names() { static auto* m = new std::map<std::string, Mutex*>; return *m; }

struct Mutex : Object {
    Monitor m;
    DWORD owner = 0;
    int depth = 0;
    std::string name;
    explicit Mutex(bool owned) : Object(Kind::Mutex) {
        if (owned) { owner = GetCurrentThreadId(); depth = 1; }
    }
    ~Mutex() override {
        if (name.empty()) return;
        pthread_mutex_lock(&g_names_mu);
        auto it = names().find(name);
        if (it != names().end() && it->second == this) names().erase(it);
        pthread_mutex_unlock(&g_names_mu);
    }
    DWORD wait(uint64_t deadline) override {
        const DWORD me = GetCurrentThreadId();
        m.lock();
        while (depth && owner != me)
            if (!m.wait_until(deadline)) break;
        const bool got = !depth || owner == me;
        if (got) { owner = me; ++depth; }
        m.unlock();
        return got ? WAIT_OBJECT_0 : WAIT_TIMEOUT;
    }
};

struct Timer : Object {
    Monitor m;
    const bool manual;
    bool set = false;
    uint64_t due = kForever, period = 0;
    explicit Timer(bool man) : Object(Kind::Timer), manual(man) {}
    DWORD wait(uint64_t deadline) override {
        m.lock();
        for (;;) {
            const uint64_t now = now_ns();
            if (now >= due) {
                set = true;
                due = period ? due + period * ((now - due) / period + 1) : kForever;
            }
            if (set) {
                if (!manual) set = false;
                m.unlock();
                return WAIT_OBJECT_0;
            }
            if (now >= deadline) break;
            m.wait_until(due < deadline ? due : deadline);
        }
        m.unlock();
        return WAIT_TIMEOUT;
    }
};

thread_local DWORD t_last_error = 0;

HANDLE create_mutex(bool owned, const std::string& name) {
    if (name.empty()) return static_cast<Object*>(new Mutex(owned));
    pthread_mutex_lock(&g_names_mu);
    auto it = names().find(name);
    if (it != names().end()) {
        // alive unless its last reference is going right now
        int r = it->second->refs.load();
        while (r > 0 && !it->second->refs.compare_exchange_weak(r, r + 1)) {}
        if (r > 0) {
            Mutex* m = it->second;
            pthread_mutex_unlock(&g_names_mu);
            SetLastError(ERROR_ALREADY_EXISTS);
            return static_cast<Object*>(m);
        }
    }
    Mutex* m = new Mutex(owned);
    m->name = name;
    names()[name] = m;
    pthread_mutex_unlock(&g_names_mu);
    SetLastError(ERROR_SUCCESS);
    return static_cast<Object*>(m);
}

}  // namespace
}  // namespace nxwin

using namespace nxwin;

DWORD GetLastError() { return t_last_error; }
void SetLastError(DWORD e) { t_last_error = e; }

BOOL CloseHandle(HANDLE h) {
    const intptr_t v = reinterpret_cast<intptr_t>(h);
    if (v == -1 || v == -2) return TRUE;                    // the pseudo handles
    Object* o = any_object(h);
    if (!o) { SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
    release(o);
    return TRUE;
}
BOOL DuplicateHandle(HANDLE, HANDLE src, HANDLE, HANDLE* dst, DWORD, BOOL, DWORD) {
    Object* o = src == GetCurrentThread() ? current_thread_object() : any_object(src);
    if (!o) { SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
    retain(o);
    *dst = o;
    return TRUE;
}
DWORD WaitForSingleObject(HANDLE h, DWORD ms) {
    Object* o = any_object(h);
    if (!o) { SetLastError(ERROR_INVALID_HANDLE); return WAIT_FAILED; }
    return o->wait(ms == INFINITE ? kForever : now_ns() + ms_to_ns(ms));
}
DWORD WaitForMultipleObjects(DWORD n, const HANDLE* h, BOOL all, DWORD ms) {
    if (!all && n != 1) { SetLastError(ERROR_NOT_SUPPORTED); return WAIT_FAILED; }
    // One after the other: enough for threads and processes, which stay signalled. Taking several events or mutexes is not atomic here.
    const uint64_t deadline = ms == INFINITE ? kForever : now_ns() + ms_to_ns(ms);
    for (DWORD i = 0; i < n; ++i) {
        Object* o = any_object(h[i]);
        if (!o) { SetLastError(ERROR_INVALID_HANDLE); return WAIT_FAILED; }
        const DWORD r = o->wait(deadline);
        if (r != WAIT_OBJECT_0) return r;
    }
    return WAIT_OBJECT_0;
}
HANDLE CreateEventA(LPSECURITY_ATTRIBUTES, BOOL manual, BOOL initial, LPCSTR) { return static_cast<Object*>(new Event(manual, initial)); }
HANDLE CreateEventW(LPSECURITY_ATTRIBUTES, BOOL manual, BOOL initial, LPCWSTR) { return static_cast<Object*>(new Event(manual, initial)); }
BOOL SetEvent(HANDLE h) {
    auto* e = static_cast<Event*>(object_of(h, Kind::Event));
    if (!e) return FALSE;
    e->m.lock();
    e->set = true;
    if (e->manual) pthread_cond_broadcast(&e->m.cv);
    else pthread_cond_signal(&e->m.cv);
    e->m.unlock();
    return TRUE;
}
BOOL ResetEvent(HANDLE h) {
    auto* e = static_cast<Event*>(object_of(h, Kind::Event));
    if (!e) return FALSE;
    e->m.lock();
    e->set = false;
    e->m.unlock();
    return TRUE;
}
HANDLE CreateMutexA(LPSECURITY_ATTRIBUTES, BOOL owned, LPCSTR name) { return create_mutex(owned, name ? name : ""); }
HANDLE CreateMutexW(LPSECURITY_ATTRIBUTES, BOOL owned, LPCWSTR name) { return create_mutex(owned, name ? narrow(name) : ""); }
BOOL ReleaseMutex(HANDLE h) {
    auto* o = static_cast<Mutex*>(object_of(h, Kind::Mutex));
    if (!o) return FALSE;
    o->m.lock();
    const bool mine = o->depth && o->owner == GetCurrentThreadId();
    if (mine && --o->depth == 0) {
        o->owner = 0;
        pthread_cond_signal(&o->m.cv);
    }
    o->m.unlock();
    if (!mine) SetLastError(288 /* ERROR_NOT_OWNER */);
    return mine;
}
HANDLE CreateWaitableTimerExW(LPSECURITY_ATTRIBUTES, LPCWSTR, DWORD flags, DWORD) {
    return static_cast<Object*>(new Timer((flags & CREATE_WAITABLE_TIMER_MANUAL_RESET) != 0));
}
BOOL SetWaitableTimer(HANDLE h, const LARGE_INTEGER* due, LONG period_ms, PTIMERAPCROUTINE, LPVOID, BOOL) {
    auto* t = static_cast<Timer*>(object_of(h, Kind::Timer));
    if (!t) return FALSE;
    uint64_t wait = 0;
    if (due->QuadPart < 0) {
        wait = static_cast<uint64_t>(-due->QuadPart) * 100;                 // relative, in 100 ns units
    } else {
        FILETIME ft;
        GetSystemTimePreciseAsFileTime(&ft);
        const int64_t now = static_cast<int64_t>(uint64_t{ft.dwHighDateTime} << 32 | ft.dwLowDateTime);
        wait = due->QuadPart > now ? static_cast<uint64_t>(due->QuadPart - now) * 100 : 0;
    }
    t->m.lock();
    t->set = false;
    t->due = now_ns() + wait;
    t->period = period_ms > 0 ? static_cast<uint64_t>(period_ms) * 1000000 : 0;
    pthread_cond_broadcast(&t->m.cv);
    t->m.unlock();
    return TRUE;
}
BOOL SetWaitableTimerEx(HANDLE h, const LARGE_INTEGER* due, LONG period_ms, PTIMERAPCROUTINE f, LPVOID a, REASON_CONTEXT*, ULONG) {
    return SetWaitableTimer(h, due, period_ms, f, a, FALSE);
}
