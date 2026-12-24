// SPDX-License-Identifier: GPL-3.0-or-later
// The host's side of the layer on the PlayStation 5, over the payload SDK's platform library. Memory is direct memory: committed in 64 KiB
// units, protected in 16 KiB pages (the SDK's platform/docs/PROBE.md has the measurements this relies on).
#include "nxwin.h"

#include <pthread_np.h>
#include <ps5platform/kernel.h>
#include <ps5platform/klog.h>
#include <ps5platform/memory.h>
#include <ps5platform/shm.h>
#include <sched.h>
#include <sys/mman.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <vector>

extern "C" char __executable_start[];                              // the linker's
extern "C" char __image_end[] __attribute__((weak));               // the layout's: the SDK's for payloads, ps5/link-title.sh's for the title

namespace nxwin::host {

size_t page() { return PS5_KERNEL_PAGE_SIZE; }

// A platform reservation is a multiple of 64 KiB; so is every one the layer makes, but for its tail.
static constexpr size_t unit(size_t n) { return (n + PS5_KERNEL_DIRECT_ALIGNMENT - 1) & ~(PS5_KERNEL_DIRECT_ALIGNMENT - 1); }
static_assert(PROT_READ == PS5_SHM_READ && PROT_WRITE == PS5_SHM_WRITE && PROT_EXEC == PS5_SHM_EXEC);

// A refused kernel call, in the log of the console and on standard error (the first ones: a caller may go on trying).
static bool checked(const char* what, int rc, size_t size) {
    if (rc == 0) return true;
    static std::atomic<int> n{0};
    if (n.fetch_add(1) < 40) {
        char line[160];
        std::snprintf(line, sizeof line, "nxwin: could not %s (%zu KiB): 0x%08x\n", what, size >> 10, static_cast<unsigned>(rc));
        sceKernelDebugOutText(0, line);
        std::fputs(line, stderr);
    }
    return false;
}

bool reserve_at(void* addr, size_t size) { return checked("reserve an address range", ps5_vrange_reserve_at(addr, unit(size)), size); }
void* reserve(size_t size, size_t align) {
    void* p = nullptr;
    return ps5_vrange_reserve(unit(size), nullptr, std::max(align, PS5_KERNEL_DIRECT_ALIGNMENT), &p) == 0 ? p : nullptr;
}
bool release(void* addr, size_t size) { return ps5_vrange_release(addr, unit(size)) == 0; }
bool commit(void* addr, size_t size, int prot) { return checked("commit memory", ps5_vrange_commit(addr, size, prot), size); }
bool decommit(void* addr, size_t size) {
    // The platform keeps a partly covered unit, zeroed and still accessible: take the access away as a decommit does.
    return ps5_vrange_decommit(addr, size) == 0 && sceKernelMprotect(addr, size, 0) == 0;
}
bool protect(void* addr, size_t size, int prot) { return sceKernelMprotect(addr, size, prot) == 0; }

// A section is made of pieces of direct memory, taken as it is committed: the guest's heap reserves more than the console has. Each piece is
// mapped into every view that shows it. The caller holds the region table exclusive.
struct Section {
    struct Piece { size_t offset; ps5_shm shm; };
    struct View { char* addr; size_t offset, size; };
    size_t size;
    std::vector<Piece> pieces;
    std::vector<View> views;
};
static int piece_map(const Section::Piece& p, const Section::View& v) {
    const size_t lo = std::max(p.offset, v.offset), hi = std::min(p.offset + p.shm.bytes, v.offset + v.size);
    if (lo >= hi) return 0;
    void *at = v.addr + (lo - v.offset), *got = nullptr;
    const int rc = ps5_shm_map(&p.shm, lo - p.offset, hi - lo, at, PS5_SHM_READ | PS5_SHM_WRITE, PS5_SHM_FIXED, &got);
    return rc ? rc : sceKernelMprotect(at, hi - lo, 0);
}
Section* section_create(size_t size) { return new Section{unit(size), {}, {}}; }
void section_destroy(Section* s) {
    for (Section::Piece& p : s->pieces) ps5_shm_destroy(&p.shm);
    delete s;
}
bool section_map(Section* s, size_t offset, size_t size, void* addr) {
    const Section::View v{static_cast<char*>(addr), offset, size};
    for (const Section::Piece& p : s->pieces)
        if (!checked("map a section view", piece_map(p, v), size)) return false;     // the caller releases the whole view
    s->views.push_back(v);
    return true;
}
void section_unmap(Section* s, void* addr) {
    std::erase_if(s->views, [addr](const Section::View& v) { return v.addr == addr; });
}
bool section_commit(Section* s, size_t offset, size_t size) {
    const size_t end = offset + size;
    for (size_t want = size; offset < end;) {
        want = std::min(want, end - offset);
        Section::Piece p{offset, {}};
        const int rc = ps5_shm_create(want, &p.shm);         // zeroed
        if (rc != 0) {
            if (want <= kSectionUnit) return checked("take memory for a section", rc, want);
            want = std::max(kSectionUnit, want / 2 & ~(kSectionUnit - 1));      // no free run that long
            continue;
        }
        s->pieces.push_back(p);
        for (const Section::View& v : s->views)
            if (!checked("map section memory", piece_map(p, v), want)) return false;
        offset += p.shm.bytes;
    }
    return true;
}

bool query(const void* addr, uint64_t* start, uint64_t* end, int* prot, bool* mapped) {
    void *lo = nullptr, *hi = nullptr;
    uint32_t p = 0;
    if (sceKernelQueryMemoryProtection(const_cast<void*>(addr), &lo, &hi, &p) != 0) {
        *mapped = false;
        *prot = PROT_NONE;
        *start = reinterpret_cast<uint64_t>(addr) & ~uint64_t{PS5_KERNEL_PAGE_SIZE - 1};
        *end = *start + PS5_KERNEL_PAGE_SIZE;          // where the hole ends is not told: callers go on page by page
        return true;
    }
    *mapped = true;
    *start = reinterpret_cast<uint64_t>(lo);
    *end = reinterpret_cast<uint64_t>(hi);
    *prot = static_cast<int>(p & 7);
    return true;
}
void memory_status(uint64_t* total, uint64_t* avail) {
    ps5_memory_stats s{};
    *total = *avail = 0;
    if (!ps5_memory_query(&s)) return;
    *total = s.total_bytes;
    *avail = s.free_bytes;
}
uint64_t resident_bytes() {
    ps5_memory_stats s{};
    return ps5_memory_query(&s) ? s.total_bytes - s.free_bytes : 0;
}

HANDLE process_start(const char*, const std::vector<std::string>&) { return nullptr; }       // a title is one process
bool process_exit_code(HANDLE, DWORD*) { return false; }
void process_kill(HANDLE) {}

uint64_t process_affinity() {
    static const uint64_t mask = [] {
        uint64_t m = 0;
        return scePthreadGetaffinity(pthread_self(), &m) == 0 && m ? m : uint64_t{0x1fff};      // a title has CPUs 0 to 12
    }();
    return mask;
}
int processor_count() { return __builtin_popcountll(process_affinity()); }
std::string exe_path() { return "/app0/eboot.bin"; }
void debug_write(const char* s) { sceKernelDebugOutText(0, s); }
void exit_now(int code) { _exit(code); }

// ---- threads ----
bool thread_stack(pthread_t t, uint64_t* low, uint64_t* high) {
    pthread_attr_t a;
    if (pthread_attr_init(&a) != 0) return false;
    void* p = nullptr;
    size_t n = 0;
    const bool ok = pthread_attr_get_np(t, &a) == 0 && pthread_attr_getstack(&a, &p, &n) == 0;
    pthread_attr_destroy(&a);
    *low = reinterpret_cast<uint64_t>(p);
    *high = *low + n;
    return ok;
}
bool thread_cpu_ns(pthread_t, bool self, uint64_t* ns) {
    timespec ts;
    if (!self || clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts) != 0) return false;    // another thread's clock answers with the caller's
    *ns = static_cast<uint64_t>(ts.tv_sec) * 1000000000 + static_cast<uint64_t>(ts.tv_nsec);
    return true;
}
void thread_priority(pthread_t t, int prio) {
    // 256 is the most urgent of a title's priorities, 767 the least, 700 what a thread starts with.
    const int p = prio >= THREAD_PRIORITY_TIME_CRITICAL ? 640 : prio <= THREAD_PRIORITY_IDLE ? 760 : 700 - 10 * prio;
    int policy = 0;
    sched_param sp{};
    if (pthread_getschedparam(t, &policy, &sp) != 0) return;
    sp.sched_priority = p;
    pthread_setschedparam(t, policy, &sp);
}
void thread_affinity(pthread_t t, uint64_t mask) { scePthreadSetaffinity(t, mask); }
int current_cpu() { return sceKernelGetCurrentCpu(); }
void thread_name(pthread_t t, const char* name) { pthread_set_name_np(t, name); }

// ---- libraries: a title is one file ----
void* library_open(const char*) { return nullptr; }
void library_close(void*) {}
void* library_symbol(void*, const char*) { return nullptr; }
void* image_base(const void* pc) {
    const char* p = static_cast<const char*>(pc);
    const char* end = __image_end ? __image_end : __executable_start + (size_t{1} << 30);
    return p >= __executable_start && p < end ? __executable_start : nullptr;
}

}  // namespace nxwin::host
