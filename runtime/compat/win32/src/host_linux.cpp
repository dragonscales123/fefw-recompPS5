// SPDX-License-Identifier: GPL-3.0-or-later
// The host's side of the layer on Linux (the test host).
#include "nxwin.h"

#include <dlfcn.h>
#include <fcntl.h>
#include <sched.h>
#include <signal.h>
#include <spawn.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>

namespace nxwin::host {

size_t page() {
    static const size_t v = static_cast<size_t>(sysconf(_SC_PAGESIZE));
    return v;
}

static constexpr int kPrivate = MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE;
bool reserve_at(void* addr, size_t size) {
    void* p = mmap(addr, size, PROT_NONE, kPrivate | MAP_FIXED_NOREPLACE, -1, 0);
    if (p == addr) return true;
    if (p != MAP_FAILED) munmap(p, size);           // a kernel without the flag takes the address as a hint
    return false;
}
void* reserve(size_t size, size_t align) {
    void* p = mmap(nullptr, size + align, PROT_NONE, kPrivate, -1, 0);
    if (p == MAP_FAILED) return nullptr;
    const auto a = reinterpret_cast<uintptr_t>(p), base = (a + align - 1) & ~(align - 1);
    if (base > a) munmap(p, base - a);
    if (a + align > base) munmap(reinterpret_cast<void*>(base + size), a + align - base);
    return reinterpret_cast<void*>(base);
}
bool release(void* addr, size_t size) { return munmap(addr, size) == 0; }
bool commit(void* addr, size_t size, int prot) { return mprotect(addr, size, prot) == 0; }
bool decommit(void* addr, size_t size) { return mmap(addr, size, PROT_NONE, kPrivate | MAP_FIXED, -1, 0) == addr; }
bool protect(void* addr, size_t size, int prot) { return mprotect(addr, size, prot) == 0; }

struct Section { int fd; };
Section* section_create(size_t size) {
    const int fd = memfd_create("nxwin", MFD_CLOEXEC);
    if (fd < 0) return nullptr;
    if (ftruncate(fd, static_cast<off_t>(size)) != 0) { close(fd); return nullptr; }
    return new Section{fd};
}
void section_destroy(Section* s) {
    close(s->fd);
    delete s;
}
bool section_map(Section* s, size_t offset, size_t size, void* addr) {
    return mmap(addr, size, PROT_NONE, MAP_SHARED | MAP_FIXED | MAP_NORESERVE, s->fd, static_cast<off_t>(offset)) == addr;
}
void section_unmap(Section*, void*) {}
bool section_commit(Section*, size_t, size_t) { return true; }       // the kernel gives the file its pages at their first use

// Reads /proc/self/maps without allocating: it also runs in fault handlers. An address in no mapping gives the hole around it.
bool query(const void* addr, uint64_t* start, uint64_t* end, int* prot, bool* mapped) {
    const int fd = open("/proc/self/maps", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    const auto a = reinterpret_cast<uint64_t>(addr);
    char buf[4096], line[128];
    size_t n = 0;
    uint64_t hole = 0;
    bool found = false;
    *mapped = false;
    *prot = PROT_NONE;
    *end = uint64_t{1} << 47;
    for (ssize_t r; !found && ((r = read(fd, buf, sizeof buf)) > 0 || (r < 0 && errno == EINTR));) {
        for (ssize_t i = 0; i < r && !found; ++i) {
            if (buf[i] != '\n') { if (n < sizeof line - 1) line[n++] = buf[i]; continue; }
            line[n] = 0;
            n = 0;
            char* p = line;
            const uint64_t lo = strtoull(p, &p, 16), hi = strtoull(p + 1, &p, 16);
            if (a < lo) { *end = lo; found = true; break; }
            if (a < hi) {
                hole = lo;
                *end = hi;
                *mapped = found = true;
                *prot = (p[1] == 'r' ? PROT_READ : 0) | (p[2] == 'w' ? PROT_WRITE : 0) | (p[3] == 'x' ? PROT_EXEC : 0);
                break;
            }
            hole = hi;
        }
    }
    close(fd);
    *start = hole;
    return true;
}

static uint64_t proc_value(const char* file, const char* key) {        // kB lines
    uint64_t v = 0;
    if (FILE* f = fopen(file, "r")) {
        char line[256];
        const size_t n = strlen(key);
        while (fgets(line, sizeof line, f))
            if (strncmp(line, key, n) == 0) { v = strtoull(line + n, nullptr, 10) * 1024; break; }
        fclose(f);
    }
    return v;
}
void memory_status(uint64_t* total, uint64_t* avail) {
    *total = proc_value("/proc/meminfo", "MemTotal:");
    *avail = proc_value("/proc/meminfo", "MemAvailable:");
}
uint64_t resident_bytes() { return proc_value("/proc/self/status", "VmRSS:"); }

// ---- child processes ----
struct Process : Object {
    pid_t pid = 0;
    bool done = false;
    int status = 0;
    pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
    Process() : Object(Kind::Process) {}
    bool poll() {
        pthread_mutex_lock(&mu);
        if (!done && waitpid(pid, &status, WNOHANG) == pid) done = true;
        const bool r = done;
        pthread_mutex_unlock(&mu);
        return r;
    }
    DWORD wait(uint64_t deadline) override {
        while (!poll()) {
            if (now_ns() >= deadline) return WAIT_TIMEOUT;
            Sleep(2);
        }
        return WAIT_OBJECT_0;
    }
};
HANDLE process_start(const char* exe, const std::vector<std::string>& args) {
    std::vector<char*> argv;
    for (const auto& a : args) argv.push_back(const_cast<char*>(a.c_str()));
    argv.push_back(nullptr);
    pid_t pid = 0;
    if (posix_spawn(&pid, exe, nullptr, nullptr, argv.data(), environ) != 0) return nullptr;
    auto* p = new Process;
    p->pid = pid;
    return static_cast<Object*>(p);
}
bool process_exit_code(HANDLE h, DWORD* code) {
    auto* p = static_cast<Process*>(object_of(h, Kind::Process));
    if (!p) return false;
    // an exit code has 8 bits here
    *code = !p->poll() ? 259 : WIFEXITED(p->status) ? static_cast<DWORD>(WEXITSTATUS(p->status)) : 0xC0000000u | static_cast<DWORD>(WTERMSIG(p->status));
    return true;
}
void process_kill(HANDLE h) {
    auto* p = static_cast<Process*>(object_of(h, Kind::Process));
    if (p && !p->poll()) kill(p->pid, SIGKILL);
}

int processor_count() {
    static const int n = static_cast<int>(sysconf(_SC_NPROCESSORS_ONLN));
    return n;
}
std::string exe_path() {
    char buf[4096];
    const ssize_t n = readlink("/proc/self/exe", buf, sizeof buf);
    return n > 0 ? std::string(buf, static_cast<size_t>(n)) : std::string();
}
void debug_write(const char* s) {
    if (write(2, s, strlen(s)) < 0) return;
}
void exit_now(int code) { _exit(code); }

// ---- threads ----
bool thread_stack(pthread_t t, uint64_t* low, uint64_t* high) {
    pthread_attr_t a;
    if (pthread_getattr_np(t, &a) != 0) return false;
    void* p = nullptr;
    size_t n = 0;
    const bool ok = pthread_attr_getstack(&a, &p, &n) == 0;
    pthread_attr_destroy(&a);
    *low = reinterpret_cast<uint64_t>(p);
    *high = *low + n;
    return ok;
}
bool thread_cpu_ns(pthread_t t, bool self, uint64_t* ns) {
    clockid_t c = CLOCK_THREAD_CPUTIME_ID;
    timespec ts;
    if ((!self && pthread_getcpuclockid(t, &c) != 0) || clock_gettime(c, &ts) != 0) return false;
    *ns = static_cast<uint64_t>(ts.tv_sec) * 1000000000 + static_cast<uint64_t>(ts.tv_nsec);
    return true;
}
void thread_priority(pthread_t, int) {}             // raising one needs rights a test run does not have
static cpu_set_t start_set() {
    cpu_set_t s;
    CPU_ZERO(&s);
    sched_getaffinity(0, sizeof s, &s);
    return s;
}
uint64_t process_affinity() {
    static const uint64_t mask = [] {
        const cpu_set_t s = start_set();
        uint64_t m = 0;
        for (int i = 0; i < 64; ++i)
            if (CPU_ISSET(i, &s)) m |= uint64_t{1} << i;
        return m;
    }();
    return mask;
}
void thread_affinity(pthread_t t, uint64_t mask) {
    cpu_set_t s;
    CPU_ZERO(&s);
    for (int i = 0; i < 64; ++i)
        if (mask >> i & 1) CPU_SET(i, &s);
    pthread_setaffinity_np(t, sizeof s, &s);
}
int current_cpu() { return sched_getcpu(); }
void thread_name(pthread_t t, const char* name) {
    char s[16];
    snprintf(s, sizeof s, "%s", name);              // the kernel's limit
    pthread_setname_np(t, s);
}

// ---- libraries ----
void* library_open(const char* path) { return dlopen(path, RTLD_NOW | RTLD_LOCAL); }
void library_close(void* lib) { dlclose(lib); }
void* library_symbol(void* lib, const char* name) { return dlsym(lib, name); }
void* image_base(const void* pc) {
    Dl_info i;
    return dladdr(pc, &i) ? i.dli_fbase : nullptr;
}

}  // namespace nxwin::host
