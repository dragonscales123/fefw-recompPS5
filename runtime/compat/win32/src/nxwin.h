// SPDX-License-Identifier: GPL-3.0-or-later
// Inside of the compat layer (../README.md).
#pragma once
#include <windows.h>
#include "nxwin_host.h"

#include <pthread.h>

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

namespace nxwin {

// ---- time ----
uint64_t now_ns();                       // monotonic
timespec abs_deadline(uint64_t ns_from_now);
constexpr uint64_t kForever = ~0ull;
inline uint64_t ms_to_ns(DWORD ms) { return ms == INFINITE ? kForever : uint64_t{ms} * 1000000ull; }

// A pthread mutex and condition variable on the monotonic clock.
struct Monitor {
    pthread_mutex_t mu;
    pthread_cond_t cv;
    Monitor();
    ~Monitor();
    Monitor(const Monitor&) = delete;
    void lock() { pthread_mutex_lock(&mu); }
    void unlock() { pthread_mutex_unlock(&mu); }
    // Waits on cv until `deadline` (now_ns() time; kForever: no limit). False once the deadline has passed.
    bool wait_until(uint64_t deadline);
};

// ---- handles ----
enum class Kind { Process, Event, Mutex, Timer, Thread, File, Section, Find, Snapshot };
struct Object {
    const uint32_t magic = 0x4e58574f;   // "NXWO"
    const Kind kind;
    std::atomic<int> refs{1};
    explicit Object(Kind k) : kind(k) {}
    virtual ~Object() = default;
    // Takes the object when it is signalled, waiting until `deadline`: WAIT_OBJECT_0, WAIT_ABANDONED, WAIT_TIMEOUT or WAIT_FAILED.
    virtual DWORD wait(uint64_t deadline);
};
void retain(Object* o);
void release(Object* o);
Object* object_of(HANDLE h, Kind k);     // nullptr (ERROR_INVALID_HANDLE) for anything else; no reference taken
struct ObjectGuard {                     // releases on scope exit
    Object* o;
    ~ObjectGuard() { if (o) release(o); }
};

// ---- threads (threads.cpp) ----
Object* current_thread_object();         // no reference taken; made on first use for a thread this layer did not start
void park_thread_released();             // sync.cpp: a thread this layer started is ending
std::vector<DWORD> thread_ids();
void on_suspend_signal(const CONTEXT& cx);  // threads.cpp, from fault.cpp's handler: holds the thread while it is suspended
void fault_thread_setup();               // fault.cpp: this thread's signal stack
void fault_thread_teardown();

// ---- strings ----
std::string narrow(const wchar_t* w, size_t n = static_cast<size_t>(-1));
std::wstring widen(const char* s, size_t n = static_cast<size_t>(-1));
std::string host_path(const char* p);    // '\' to '/'
DWORD error_from_errno(int e);

// ---- the host's side of memory (host_linux.cpp, host_ps5.cpp) ----
// Addresses and sizes are multiples of host_page(). Protection: PROT_* bits.
namespace host {
size_t page();
bool reserve_at(void* addr, size_t size);              // exactly there, over nothing that is mapped; no access
void* reserve(size_t size, size_t align);              // anywhere
bool release(void* addr, size_t size);                 // the whole reservation, whatever is mapped in it
bool commit(void* addr, size_t size, int prot);        // zeroed private memory inside a reservation (pages not committed yet)
bool decommit(void* addr, size_t size);                // back to a reservation
bool protect(void* addr, size_t size, int prot);
struct Section;                                         // memory with several views
constexpr size_t kSectionUnit = size_t{2} << 20;        // sections get their memory in pieces of this size, as they are committed
Section* section_create(size_t size);                   // a multiple of 64 KiB; no memory yet
void section_destroy(Section* s);
bool section_map(Section* s, size_t offset, size_t size, void* addr);      // over a reservation; no access
void section_unmap(Section* s, void* addr);                               // forgets the view; release() follows
bool section_commit(Section* s, size_t offset, size_t size);              // whole units not committed yet: zeros, in every view, no access
bool query(const void* addr, uint64_t* start, uint64_t* end, int* prot, bool* mapped);    // memory this layer did not map
void memory_status(uint64_t* total, uint64_t* avail);
uint64_t resident_bytes();
HANDLE process_start(const char* exe, const std::vector<std::string>& args);       // an Object of Kind::Process, or nullptr
bool process_exit_code(HANDLE h, DWORD* code);
void process_kill(HANDLE h);
int processor_count();
std::string exe_path();
void debug_write(const char* s);
[[noreturn]] void exit_now(int code);
// threads
bool thread_stack(pthread_t t, uint64_t* low, uint64_t* high);
bool thread_cpu_ns(pthread_t t, bool self, uint64_t* ns);          // false where the system can't tell it for another thread
void thread_priority(pthread_t t, int win_prio);
void thread_affinity(pthread_t t, uint64_t mask);
uint64_t process_affinity();
int current_cpu();
void thread_name(pthread_t t, const char* name);
// libraries
void* library_open(const char* path);
void library_close(void* lib);
void* library_symbol(void* lib, const char* name);
void* image_base(const void* pc);                                  // the executable or library that holds pc, or nullptr
}

}  // namespace nxwin
