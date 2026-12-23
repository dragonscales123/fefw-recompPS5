// SPDX-License-Identifier: GPL-3.0-or-later
// Slim locks, condition variables and WaitOnAddress on one parking lot: waiters sit in a hash table keyed by the address they wait on,
// each on its own monitor, so nothing here needs a futex (the PS5 has none a title can count on). A waiter is queued while the
// bucket's lock is held and after the lock word was looked at, and a waker takes the bucket's lock to dequeue: no wake-up is lost.
//
// SRWLOCK word: bit 0 exclusive, bit 1 waiters queued, the shared holders from bit 2 on.
#include "nxwin.h"

#include <ctime>
#include <new>

namespace nxwin {

uint64_t now_ns() {
    timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return static_cast<uint64_t>(t.tv_sec) * 1000000000ull + static_cast<uint64_t>(t.tv_nsec);
}

Monitor::Monitor() {
    pthread_mutex_init(&mu, nullptr);
    pthread_condattr_t a;
    pthread_condattr_init(&a);
    pthread_condattr_setclock(&a, CLOCK_MONOTONIC);
    pthread_cond_init(&cv, &a);
    pthread_condattr_destroy(&a);
}
Monitor::~Monitor() {
    pthread_cond_destroy(&cv);
    pthread_mutex_destroy(&mu);
}
bool Monitor::wait_until(uint64_t deadline) {
    if (deadline == kForever) {
        pthread_cond_wait(&cv, &mu);
        return true;
    }
    if (now_ns() >= deadline) return false;
    timespec t;
    t.tv_sec = static_cast<time_t>(deadline / 1000000000ull);
    t.tv_nsec = static_cast<long>(deadline % 1000000000ull);
    pthread_cond_timedwait(&cv, &mu, &t);
    return true;       // the caller looks at its condition, then at the clock on the next round
}

namespace {

enum WaitKind : uint8_t { kExclusive, kShared, kCondition, kAddress };

struct Parker {
    Monitor m;
    bool signalled = false;      // under m
    Parker* free_next = nullptr;
};
struct Waiter {
    const void* key;
    Parker* parker;
    Waiter* next = nullptr;
    WaitKind kind;
    bool queued = true;          // under the bucket's lock
    uintptr_t* count = nullptr;  // a condition variable's sleepers, counted down when this one leaves the queue (not later: the variable may
                                 // be gone once its last sleeper has been woken)
};
struct Bucket {
    pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
    Waiter* head = nullptr;
    Waiter* tail = nullptr;
};
constexpr size_t kBuckets = 1024;
Bucket g_buckets[kBuckets];
Bucket& bucket_of(const void* p) {
    uint64_t h = reinterpret_cast<uint64_t>(p) >> 2;
    h *= 0x9E3779B97F4A7C15ull;
    return g_buckets[h >> 54];
}

// Parkers are never freed: a waker may still hold one's monitor after its waiter has gone on. Threads of this layer give theirs back when
// they end; any other thread's stays with the pool's total.
pthread_mutex_t g_pool_mu = PTHREAD_MUTEX_INITIALIZER;
Parker* g_pool = nullptr;
thread_local Parker* t_parker = nullptr;
Parker* my_parker() {
    if (t_parker) return t_parker;
    pthread_mutex_lock(&g_pool_mu);
    Parker* p = g_pool;
    if (p) g_pool = p->free_next;
    pthread_mutex_unlock(&g_pool_mu);
    if (!p) p = new Parker;
    return t_parker = p;
}

void enqueue(Bucket& b, Waiter& w) {
    w.parker->m.lock();
    w.parker->signalled = false;
    w.parker->m.unlock();
    if (b.tail) b.tail->next = &w;
    else b.head = &w;
    b.tail = &w;
}
void unlink(Bucket& b, Waiter* prev, Waiter* w) {
    (prev ? prev->next : b.head) = w->next;
    if (b.tail == w) b.tail = prev;
    w->next = nullptr;
    w->queued = false;
    if (w->count) std::atomic_ref<uintptr_t>(*w->count).fetch_sub(1, std::memory_order_relaxed);
}
void signal(Parker* p) {
    p->m.lock();
    p->signalled = true;
    pthread_cond_signal(&p->m.cv);
    p->m.unlock();
}
// Blocks until signalled. On a timeout takes the waiter out of its bucket; false then (true when a waker got there first).
bool park(Bucket& b, Waiter& w, uint64_t deadline) {
    Parker* p = w.parker;
    p->m.lock();
    while (!p->signalled)
        if (!p->m.wait_until(deadline)) break;
    const bool got = p->signalled;
    p->m.unlock();
    if (got) return true;
    pthread_mutex_lock(&b.mu);
    if (w.queued) {
        Waiter* prev = nullptr;
        for (Waiter* i = b.head; i; prev = i, i = i->next)
            if (i == &w) { unlink(b, prev, i); break; }
        pthread_mutex_unlock(&b.mu);
        return false;
    }
    pthread_mutex_unlock(&b.mu);
    p->m.lock();                 // dequeued: its signal is on the way, and the parker must not be reused before it lands
    while (!p->signalled) p->m.wait_until(kForever);
    p->m.unlock();
    return true;
}
// Dequeues waiters on `key`: one, or all. Returns them as a list. The bucket's lock is held.
Waiter* take(Bucket& b, const void* key, bool all) {
    Waiter* out = nullptr;
    Waiter** end = &out;
    Waiter* prev = nullptr;
    for (Waiter* i = b.head; i;) {
        Waiter* next = i->next;
        if (i->key == key) {
            unlink(b, prev, i);
            *end = i;
            end = &i->next;
            if (!all) break;
        } else {
            prev = i;
        }
        i = next;
    }
    return out;
}
void signal_list(Waiter* w) {
    while (w) {
        Waiter* next = w->next;      // read first: the waiter's frame may go as soon as it is signalled
        signal(w->parker);
        w = next;
    }
}
void wake(const void* key, bool all) {
    Bucket& b = bucket_of(key);
    pthread_mutex_lock(&b.mu);
    Waiter* w = take(b, key, all);
    pthread_mutex_unlock(&b.mu);
    signal_list(w);
}

constexpr uintptr_t kX = 1, kW = 2, kS = 4;
std::atomic_ref<uintptr_t> word(SRWLOCK* l) { return std::atomic_ref<uintptr_t>(l->Ptr); }
constexpr int kSpins = 40;

template <class Free, class Take>
void lock_slow(SRWLOCK* l, WaitKind kind, Free is_free, Take taken) {
    auto a = word(l);
    for (;;) {
        for (int i = 0; i < kSpins; ++i) {
            uintptr_t s = a.load(std::memory_order_relaxed);
            if (is_free(s) && a.compare_exchange_weak(s, taken(s), std::memory_order_acquire, std::memory_order_relaxed)) return;
            YieldProcessor();
        }
        Bucket& b = bucket_of(l);
        Waiter w{l, my_parker(), nullptr, kind};
        pthread_mutex_lock(&b.mu);
        uintptr_t s = a.load(std::memory_order_relaxed);
        for (;;) {
            if (is_free(s)) {
                if (a.compare_exchange_weak(s, taken(s), std::memory_order_acquire, std::memory_order_relaxed)) {
                    pthread_mutex_unlock(&b.mu);
                    return;
                }
            } else if ((s & kW) || a.compare_exchange_weak(s, s | kW, std::memory_order_relaxed)) {
                break;
            }
        }
        enqueue(b, w);
        pthread_mutex_unlock(&b.mu);
        park(b, w, kForever);
    }
}

// The lock was let go with waiters queued: the first one tries again, with every other shared waiter if it is a shared one.
void unlock_wake(SRWLOCK* l) {
    Bucket& b = bucket_of(l);
    pthread_mutex_lock(&b.mu);
    Waiter* out = take(b, l, false);
    if (out && out->kind == kShared) {
        Waiter** end = &out->next;
        Waiter* prev = nullptr;
        for (Waiter* i = b.head; i;) {
            Waiter* next = i->next;
            if (i->key == l && i->kind == kShared) {
                unlink(b, prev, i);
                *end = i;
                end = &i->next;
            } else {
                prev = i;
            }
            i = next;
        }
    }
    bool more = false;
    for (Waiter* i = b.head; i && !more; i = i->next) more = i->key == l;
    // Found nobody: another release got to them first, and the lock itself may be gone by now.
    if (out && !more) word(l).fetch_and(~kW, std::memory_order_relaxed);
    pthread_mutex_unlock(&b.mu);
    signal_list(out);
}

bool free_exclusive(uintptr_t s) { return (s & ~kW) == 0; }
// The fast path leaves a lock with waiters queued to the slow one, which spins first: enough to let a writer in between readers. The slow
// path does not insist on it, so a thread that already holds the lock shared can take it again behind a queued writer.
bool free_shared(uintptr_t s) { return (s & kX) == 0; }

}  // namespace

void park_thread_released() {
    if (!t_parker) return;
    pthread_mutex_lock(&g_pool_mu);
    t_parker->free_next = g_pool;
    g_pool = t_parker;
    pthread_mutex_unlock(&g_pool_mu);
    t_parker = nullptr;
}

}  // namespace nxwin

using namespace nxwin;

void AcquireSRWLockExclusive(SRWLOCK* l) {
    uintptr_t s = 0;
    if (word(l).compare_exchange_strong(s, kX, std::memory_order_acquire, std::memory_order_relaxed)) return;
    lock_slow(l, kExclusive, free_exclusive, [](uintptr_t v) { return v | kX; });
}
BOOLEAN TryAcquireSRWLockExclusive(SRWLOCK* l) {
    uintptr_t s = word(l).load(std::memory_order_relaxed);
    while (free_exclusive(s))
        if (word(l).compare_exchange_weak(s, s | kX, std::memory_order_acquire, std::memory_order_relaxed)) return 1;
    return 0;
}
void ReleaseSRWLockExclusive(SRWLOCK* l) {
    if (word(l).fetch_and(~kX, std::memory_order_release) & kW) unlock_wake(l);
}
void AcquireSRWLockShared(SRWLOCK* l) {
    uintptr_t s = word(l).load(std::memory_order_relaxed);
    if (!(s & (kX | kW)) && word(l).compare_exchange_strong(s, s + kS, std::memory_order_acquire, std::memory_order_relaxed)) return;
    lock_slow(l, kShared, free_shared, [](uintptr_t v) { return v + kS; });
}
BOOLEAN TryAcquireSRWLockShared(SRWLOCK* l) {
    uintptr_t s = word(l).load(std::memory_order_relaxed);
    while (free_shared(s))
        if (word(l).compare_exchange_weak(s, s + kS, std::memory_order_acquire, std::memory_order_relaxed)) return 1;
    return 0;
}
void ReleaseSRWLockShared(SRWLOCK* l) {
    const uintptr_t now = word(l).fetch_sub(kS, std::memory_order_release) - kS;
    if (now == kW) unlock_wake(l);       // the last holder left, with waiters queued
}

BOOL SleepConditionVariableSRW(CONDITION_VARIABLE* cv, SRWLOCK* l, DWORD ms, ULONG flags) {
    const uint64_t deadline = ms == INFINITE ? kForever : now_ns() + ms_to_ns(ms);
    Bucket& b = bucket_of(cv);
    Waiter w{cv, my_parker(), nullptr, kCondition, true, &cv->Ptr};
    pthread_mutex_lock(&b.mu);
    enqueue(b, w);
    std::atomic_ref<uintptr_t>(cv->Ptr).fetch_add(1, std::memory_order_seq_cst);
    pthread_mutex_unlock(&b.mu);
    const bool shared = (flags & CONDITION_VARIABLE_LOCKMODE_SHARED) != 0;
    if (shared) ReleaseSRWLockShared(l);
    else ReleaseSRWLockExclusive(l);
    const bool woken = park(b, w, deadline);
    if (shared) AcquireSRWLockShared(l);
    else AcquireSRWLockExclusive(l);
    if (!woken) SetLastError(ERROR_TIMEOUT);
    return woken;
}
// cv->Ptr counts the sleepers: nobody asleep, nothing to look for.
void WakeConditionVariable(CONDITION_VARIABLE* cv) {
    std::atomic_thread_fence(std::memory_order_seq_cst);
    if (std::atomic_ref<uintptr_t>(cv->Ptr).load(std::memory_order_seq_cst)) wake(cv, false);
}
void WakeAllConditionVariable(CONDITION_VARIABLE* cv) {
    std::atomic_thread_fence(std::memory_order_seq_cst);
    if (std::atomic_ref<uintptr_t>(cv->Ptr).load(std::memory_order_seq_cst)) wake(cv, true);
}

static bool same_value(volatile void* a, void* cmp, SIZE_T n) {
    switch (n) {
        case 1: return __atomic_load_n(static_cast<volatile uint8_t*>(a), __ATOMIC_SEQ_CST) == *static_cast<uint8_t*>(cmp);
        case 2: return __atomic_load_n(static_cast<volatile uint16_t*>(a), __ATOMIC_SEQ_CST) == *static_cast<uint16_t*>(cmp);
        case 4: return __atomic_load_n(static_cast<volatile uint32_t*>(a), __ATOMIC_SEQ_CST) == *static_cast<uint32_t*>(cmp);
        default: return __atomic_load_n(static_cast<volatile uint64_t*>(a), __ATOMIC_SEQ_CST) == *static_cast<uint64_t*>(cmp);
    }
}
BOOL WaitOnAddress(volatile void* addr, void* compare, SIZE_T size, DWORD ms) {
    if (size != 1 && size != 2 && size != 4 && size != 8) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    const uint64_t deadline = ms == INFINITE ? kForever : now_ns() + ms_to_ns(ms);
    const void* key = const_cast<const void*>(addr);
    Bucket& b = bucket_of(key);
    Waiter w{key, my_parker(), nullptr, kAddress};
    pthread_mutex_lock(&b.mu);
    if (!same_value(addr, compare, size)) {      // a waker changes the value first, then takes the bucket's lock
        pthread_mutex_unlock(&b.mu);
        return TRUE;
    }
    enqueue(b, w);
    pthread_mutex_unlock(&b.mu);
    if (park(b, w, deadline)) return TRUE;
    SetLastError(ERROR_TIMEOUT);
    return FALSE;
}
void WakeByAddressSingle(void* addr) { wake(addr, false); }
void WakeByAddressAll(void* addr) { wake(addr, true); }
