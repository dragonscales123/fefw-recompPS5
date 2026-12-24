// SPDX-License-Identifier: GPL-3.0-or-later
// What a PlayStation 5 title needs around main (builds with NXRT_PS5_TITLE; ps5/link-title.sh links them): the environment, a record of where
// it died before the runtime's own crash handler exists, and the way out. After the author's earlier ports (src/platform/ps5_title.cpp there).
//
// /app0 is the title's folder. /app0/env.txt has KEY=VALUE lines that become environment variables; /app0/boot.txt gets a line per step.
#include <fcntl.h>
#include <signal.h>
#include <sys/stat.h>
#include <time.h>
#include <ucontext.h>
#include <unistd.h>

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <string>

#include <ps5platform/fp.h>
#include <ps5platform/klog.h>

extern "C" int sceSystemServiceHideSplashScreen(void);
extern "C" int sceSystemServiceLoadExec(const char* path, const char* const* argv);
extern "C" int sceKernelUsleep(uint32_t us);
extern "C" char __executable_start[];

namespace {

// Written through and closed each time, so it survives a crash. No allocation: also called from the signal handler.
void note(const char* line) {
    static bool started = false;
    const int fd = open("/app0/boot.txt", O_WRONLY | O_CREAT | (started ? O_APPEND : O_TRUNC), 0666);
    started = true;
    if (fd >= 0) {
        (void)!write(fd, line, std::strlen(line));
        (void)!write(fd, "\n", 1);
        close(fd);
    }
    sceKernelDebugOutText(0, line);
    sceKernelDebugOutText(0, "\n");
}

[[noreturn]] void leave(int status) {
    char line[64];
    std::snprintf(line, sizeof line, "exit: status %d", status);
    note(line);
    std::fflush(nullptr);
    sceSystemServiceLoadExec("exit", nullptr);      // a title does not end by itself: the shell closes it
    for (;;) sceKernelUsleep(100000);
}

void read_env() {
    std::FILE* f = std::fopen("/app0/env.txt", "r");
    if (!f) return;
    char line[512];
    while (std::fgets(line, sizeof line, f)) {
        line[std::strcspn(line, "\r\n")] = 0;
        char* eq = std::strchr(line, '=');
        if (line[0] == '#' || !eq) continue;
        *eq = 0;
        setenv(line, eq + 1, 1);
    }
    std::fclose(f);
}

// Offsets are from the start of the title's code: the addresses in the map file.
void early_crash(int sig, siginfo_t* si, void* ctx) {
    const auto& m = static_cast<const ucontext_t*>(ctx)->uc_mcontext;
    const auto base = reinterpret_cast<uint64_t>(__executable_start);
    char line[256];
    std::snprintf(line, sizeof line, "crash: signal %d code %d address %p at code offset 0x%llx", sig, si ? si->si_code : 0, si ? si->si_addr : nullptr,
                  static_cast<unsigned long long>(static_cast<uint64_t>(m.mc_rip) - base));
    note(line);
    signal(sig, SIG_DFL);           // the instruction runs again and ends the title
}

[[noreturn]] void terminated() {
    note("terminate: an uncaught C++ exception, or std::terminate");
    std::abort();
}

__attribute__((constructor(101))) void title_start() {
    note("start");
    std::set_terminate(terminated);
    struct sigaction sa{};
    sa.sa_sigaction = early_crash;
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
    sigemptyset(&sa.sa_mask);
    for (int s : {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGSYS, SIGABRT, SIGTRAP}) sigaction(s, &sa, nullptr);
    ps5_fp_ieee();                  // a title starts with denormals off; new threads take over their creator's state
    sceSystemServiceHideSplashScreen();
    mkdir("/app0/tmp", 0777);
    setenv("TMPDIR", "/app0/tmp", 0);
    setenv("HOME", "/app0", 0);
    read_env();
    note("constructors");
}

}  // namespace

extern "C" {
void catchReturnFromMain(int status) { leave(status); }          // the CRT's, after main
[[noreturn]] void __wrap_exit(int status) { leave(status); }
[[noreturn]] void __wrap__exit(int status) { leave(status); }
[[noreturn]] void __wrap__Exit(int status) { leave(status); }

// libc names the console's modules do not export to a title and the platform library does not have. ps5/link-title.sh keeps them local.
int ffs(int v) { return __builtin_ffs(v); }
pid_t fork(void) { errno = ENOSYS; return -1; }
pid_t setsid(void) { errno = EPERM; return -1; }
int isatty(int) { errno = ENOTTY; return 0; }
char* tempnam(const char*, const char*) { errno = ENOSYS; return nullptr; }
char** backtrace_symbols(void* const*, int) { return nullptr; }
long pathconf(const char*, int name) {
    if (name == _PC_NAME_MAX) return 255;
    if (name == _PC_PATH_MAX) return 1024;
    if (name == _PC_LINK_MAX) return 32767;
    errno = EINVAL;
    return -1;
}
time_t timegm(struct tm* t) {           // days from the civil date, March-based years
    long long y = 1900LL + t->tm_year + t->tm_mon / 12;
    int mon = t->tm_mon % 12;
    if (mon < 0) { mon += 12; --y; }
    y -= mon < 2;
    const long long era = (y >= 0 ? y : y - 399) / 400, yoe = y - era * 400;
    const long long doy = (153 * ((mon + 10) % 12) + 2) / 5 + t->tm_mday - 1, doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return (era * 146097 + doe - 719468) * 86400 + t->tm_hour * 3600LL + t->tm_min * 60LL + t->tm_sec;
}
}
