// SPDX-License-Identifier: GPL-3.0-or-later
#include "test_framework.h"
#include "project_root.h"

#include <cstdlib>
#include <cstring>
#include <set>
#include <string>
#include <vector>

#ifdef NXRT_TEST_GAME_REGISTER
void NXRT_TEST_GAME_REGISTER();     // the test game (CMakeLists.txt NXRT_TEST_GAME): the tests run with its tables registered (docs/GAME_BOUNDARY.md)
#endif

namespace nxtest {
std::vector<Case>& cases() {
    static std::vector<Case> v;
    return v;
}
std::vector<Child>& children() {
    static std::vector<Child> v;
    return v;
}
static thread_local int t_failures = 0;
static thread_local bool t_skipped = false;
void fail(const char* file, int line, const char* expr, const std::string& detail) {
    std::printf("    FAILED %s:%d: %s %s\n", file, line, expr, detail.c_str());
    std::fflush(stdout);
    t_failures++;
}
void skip(const char* why) {
    std::printf("    SKIP: %s\n", why);
    t_skipped = true;
}
}  // namespace nxtest

static int run_tests(int argc, char** argv) {
    using namespace nxtest;
    std::setvbuf(stdout, nullptr, _IONBF, 0);
#ifdef NXRT_TEST_GAME_REGISTER
    NXRT_TEST_GAME_REGISTER();
#endif
    // The runtime opens its shader cache only from [nvn] shader_cache / NXRT_NVN_SHADER_CACHE (no work-folder fallback),
    // so the test process points it at the game's cache unless the environment already sets it.
    if (!std::getenv("NXRT_NVN_SHADER_CACHE") && !project_root().empty()) _putenv_s("NXRT_NVN_SHADER_CACHE", project_path("work/shader_cache/spirv").c_str());
    // Tests count log lines: no [log] repeat_limit in the test process unless the environment asks for one.
    if (!std::getenv("NXRT_LOG_REPEAT_LIMIT")) _putenv_s("NXRT_LOG_REPEAT_LIMIT", "0");
    if (argc >= 2 && !std::strcmp(argv[1], "--list")) {
        std::set<std::string> groups;
        for (auto& c : cases()) groups.insert(c.group);
        for (auto& g : groups) std::printf("%s\n", g.c_str());
        return 0;
    }
    if (argc >= 3 && !std::strcmp(argv[1], "--child")) {
        for (auto& c : children())
            if (!std::strcmp(c.name, argv[2])) return c.fn(argc - 3, argv + 3);
        std::fprintf(stderr, "no child mode %s\n", argv[2]);
        return 90;
    }
    const char* want = argc >= 2 ? argv[1] : "--all";
    bool all = !std::strcmp(want, "--all");
    int passed = 0, failed = 0, skipped = 0, ran = 0;
    for (auto& c : cases()) {
        std::string full = std::string(c.group) + "." + c.name;
        if (!all && full != want && std::strcmp(c.group, want) != 0) continue;
        ran++;
        t_failures = 0;
        t_skipped = false;
        std::printf("[ RUN  ] %s\n", full.c_str());
        c.fn();
        if (t_failures) {
            failed++;
            std::printf("[ FAIL ] %s (%d check(s) failed)\n", full.c_str(), t_failures);
        } else if (t_skipped) {
            skipped++;
            std::printf("[ SKIP ] %s\n", full.c_str());
        } else {
            passed++;
            std::printf("[  OK  ] %s\n", full.c_str());
        }
    }
    if (!ran) {
        std::printf("no test matches '%s'\n", want);
        return 2;
    }
    std::printf("SUMMARY %s: %d passed, %d failed, %d skipped (of %d)\n", want, passed, failed, skipped, ran);
    return failed ? 1 : 0;
}

#ifdef _WIN32
int main(int argc, char** argv) { return run_tests(argc, argv); }
#else
// The guest's messages carry 39-bit addresses, and the tests hand them buffers of the host's stack and heap: both have to lie low, as they
// do on Windows without high-entropy addresses and on the PlayStation 5. The heap is the C library's program break, next to the executable
// (no-pie); the tests run on a stack mapped here. The PlayStation 5 needs neither: its processes have their memory below 39 bits.
#include <malloc.h>
#include <pthread.h>
#include <sys/mman.h>
#include <unistd.h>

namespace {
#ifdef __PROSPERO__
// No arguments on the console: the groups come from fefw-tests.txt in /data (a payload) or /app0 (a title) (names between spaces or lines), else those about what the compat
// layer stands on. The output goes to fefw-tests.log there, unbuffered: after a crash its last line names the test.
#ifdef NXRT_PS5_TITLE
#define TEST_FOLDER "/app0"
#else
#define TEST_FOLDER "/data"
#endif
int run_payload() {
    std::vector<std::string> groups;
    if (std::FILE* f = std::fopen(TEST_FOLDER "/fefw-tests.txt", "r")) {
        char name[64];
        while (std::fscanf(f, "%63s", name) == 1) groups.push_back(name);
        std::fclose(f);
    }
    if (groups.empty()) groups = {"smoke", "sync", "memory", "write_watch", "kernel_threads", "kernel_sync", "svc_memory", "svc_fs", "svc_time", "svc_audren"};
    if (!std::freopen(TEST_FOLDER "/fefw-tests.log", "w", stdout)) return 2;
    dup2(fileno(stdout), 2);        // the compat layer names refused kernel calls there
    chdir(TEST_FOLDER);
    int rc = 0;
    for (std::string& g : groups) {
        char prog[] = "nxrt_tests";
        char* argv[] = {prog, g.data(), nullptr};
        rc |= run_tests(2, argv);
    }
    std::printf("END rc=%d\n", rc);
    return rc;
}
#endif
struct MainArgs { int argc; char** argv; int rc; };
void* main_thread(void* p) {
    auto* a = static_cast<MainArgs*>(p);
#ifdef __PROSPERO__
    if (a->argc < 2) {
        a->rc = run_payload();
        return nullptr;
    }
#endif
    a->rc = run_tests(a->argc, a->argv);
    return nullptr;
}
}  // namespace

int main(int argc, char** argv) {
    MainArgs a{argc, argv, 1};
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    constexpr size_t kStack = size_t{64} << 20;
#ifdef __PROSPERO__
    pthread_attr_setstacksize(&attr, kStack);
#else
    mallopt(M_MMAP_MAX, 0);
    mallopt(M_ARENA_MAX, 1);
    void* stack = mmap(reinterpret_cast<void*>(0x5000000000ull), kStack, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_FIXED_NOREPLACE, -1, 0);
    if (stack == MAP_FAILED) {
        std::printf("no low stack for the tests\n");
        return 2;
    }
    pthread_attr_setstack(&attr, stack, kStack);
#endif
    pthread_t t;
    if (pthread_create(&t, &attr, main_thread, &a) != 0) {
        std::printf("no thread for the tests\n");
        return 2;
    }
    pthread_join(t, nullptr);
    std::fflush(nullptr);
    _exit(a.rc);        // no destructors of static objects: the runtime's threads still use them, and libc++'s mutexes do not outlive theirs
}
#endif
