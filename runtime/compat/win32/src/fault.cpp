// SPDX-License-Identifier: GPL-3.0-or-later
// Hardware faults as Windows exceptions: signals become an EXCEPTION_RECORD and a CONTEXT, go through the vectored handlers, then the
// innermost __try of the thread, then the unhandled filter. A handler may change the registers and go on.
#include "nxwin.h"

#include <signal.h>
#include <sys/mman.h>
#include <ucontext.h>

#include <cerrno>
#include <cstdio>
#if defined(__PROSPERO__)
#include <ps5platform/context.h>
#endif

namespace nxwin {
namespace {

// Handlers write reports and walk stacks: as much room as a default Windows thread has for them in practice.
constexpr size_t kSignalStack = size_t{256} << 10;

constexpr int kMaxHandlers = 32;
struct Vectored { PVECTORED_EXCEPTION_HANDLER fn; };
// Read by a signal handler, so a table and not a list: [first, last) in calling order, slots of removed handlers are null.
std::atomic<Vectored*> g_vectored[2 * kMaxHandlers];
std::atomic<int> g_first{kMaxHandlers}, g_last{kMaxHandlers};
std::atomic<LPTOP_LEVEL_EXCEPTION_FILTER> g_unhandled{nullptr};
pthread_mutex_t g_vectored_mu = PTHREAD_MUTEX_INITIALIZER;

thread_local Guard* t_guard = nullptr;
thread_local EXCEPTION_POINTERS* t_info = nullptr;
thread_local void* t_signal_stack = nullptr;

// ---- registers ----
#if defined(__PROSPERO__)
struct FxSave { uint16_t cw, sw; uint8_t tw, r; uint16_t op; uint64_t ip, dp; uint32_t mxcsr, mask; uint8_t st[128]; M128A xmm[16]; };
#define NXWIN_REGS(X)                                                                                                              \
    X(Rax, mc_rax) X(Rcx, mc_rcx) X(Rdx, mc_rdx) X(Rbx, mc_rbx) X(Rsp, mc_rsp) X(Rbp, mc_rbp) X(Rsi, mc_rsi) X(Rdi, mc_rdi)        \
    X(R8, mc_r8) X(R9, mc_r9) X(R10, mc_r10) X(R11, mc_r11) X(R12, mc_r12) X(R13, mc_r13) X(R14, mc_r14) X(R15, mc_r15)            \
    X(Rip, mc_rip)
#define NXWIN_REG(uc, r) (uc)->uc_mcontext.r
FxSave* fx(ucontext_t* uc) { return reinterpret_cast<FxSave*>(uc->uc_mcontext.mc_fpstate); }
uint64_t& eflags(ucontext_t* uc) { return reinterpret_cast<uint64_t&>(uc->uc_mcontext.mc_rflags); }
uint64_t trap_number(ucontext_t* uc) { return uc->uc_mcontext.mc_trapno; }
uint64_t trap_error(ucontext_t* uc) { return static_cast<uint64_t>(uc->uc_mcontext.mc_err); }
#else
using FxSave = _libc_fpstate;
#define NXWIN_REGS(X)                                                                                                              \
    X(Rax, REG_RAX) X(Rcx, REG_RCX) X(Rdx, REG_RDX) X(Rbx, REG_RBX) X(Rsp, REG_RSP) X(Rbp, REG_RBP) X(Rsi, REG_RSI)                \
    X(Rdi, REG_RDI) X(R8, REG_R8) X(R9, REG_R9) X(R10, REG_R10) X(R11, REG_R11) X(R12, REG_R12) X(R13, REG_R13)                    \
    X(R14, REG_R14) X(R15, REG_R15) X(Rip, REG_RIP)
#define NXWIN_REG(uc, r) (uc)->uc_mcontext.gregs[r]
FxSave* fx(ucontext_t* uc) { return uc->uc_mcontext.fpregs; }
uint64_t& eflags(ucontext_t* uc) { return reinterpret_cast<uint64_t&>(uc->uc_mcontext.gregs[REG_EFL]); }
uint64_t trap_number(ucontext_t* uc) { return static_cast<uint64_t>(uc->uc_mcontext.gregs[REG_TRAPNO]); }
uint64_t trap_error(ucontext_t* uc) { return static_cast<uint64_t>(uc->uc_mcontext.gregs[REG_ERR]); }
#endif

void load_context(CONTEXT* cx, ucontext_t* uc) {
    memset(cx, 0, sizeof *cx);
    cx->ContextFlags = CONTEXT_FULL;
#define X(w, u) cx->w = static_cast<DWORD64>(NXWIN_REG(uc, u));
    NXWIN_REGS(X)
#undef X
    cx->EFlags = static_cast<DWORD>(eflags(uc));
    if (const FxSave* f = fx(uc)) {
        cx->MxCsr = f->mxcsr;
#if defined(__PROSPERO__)
        memcpy(&cx->Xmm0, f->xmm, sizeof(M128A) * 16);
#else
        memcpy(&cx->Xmm0, f->_xmm, sizeof(M128A) * 16);
#endif
    }
}
void store_context(ucontext_t* uc, const CONTEXT* cx) {
#define X(w, u) NXWIN_REG(uc, u) = static_cast<std::remove_reference_t<decltype(NXWIN_REG(uc, u))>>(cx->w);
    NXWIN_REGS(X)
#undef X
    eflags(uc) = (eflags(uc) & ~uint64_t{0xffffffff}) | cx->EFlags;
    if (FxSave* f = fx(uc)) {
        f->mxcsr = cx->MxCsr;
#if defined(__PROSPERO__)
        memcpy(f->xmm, &cx->Xmm0, sizeof(M128A) * 16);
#else
        memcpy(f->_xmm, &cx->Xmm0, sizeof(M128A) * 16);
#endif
    }
}

// ---- dispatch ----
[[noreturn]] void die(const EXCEPTION_RECORD& r, const CONTEXT& cx) {
    char line[200];
    snprintf(line, sizeof line, "unhandled exception %08x at %p, information %llx %llx, rsp %llx\n", r.ExceptionCode, r.ExceptionAddress,
             static_cast<unsigned long long>(r.ExceptionInformation[0]), static_cast<unsigned long long>(r.ExceptionInformation[1]),
             static_cast<unsigned long long>(cx.Rsp));
    host::debug_write(line);
    host::exit_now(static_cast<int>(r.ExceptionCode & 0xff));
}

bool vectored(EXCEPTION_POINTERS* ep) {
    const int last = g_last.load(std::memory_order_acquire);
    for (int i = g_first.load(std::memory_order_acquire); i < last; ++i) {
        const Vectored* v = g_vectored[i].load(std::memory_order_acquire);
        if (v && v->fn(ep) == EXCEPTION_CONTINUE_EXECUTION) return true;
    }
    return false;
}

// Into the innermost __try, or the end of the process.
bool frames(const EXCEPTION_RECORD& r, const CONTEXT& cx) {
    if (Guard* g = t_guard) {
        t_guard = g->prev;                      // a fault in the filter or the handler block belongs to the next one out
        g->rec = r;
        g->ctx = cx;
        g->ep = {&g->rec, &g->ctx};
        t_info = &g->ep;
        _longjmp(g->env, 1);
    }
    EXCEPTION_RECORD rr = r;
    CONTEXT cc = cx;
    EXCEPTION_POINTERS ep{&rr, &cc};
    if (auto* f = g_unhandled.load()) return f(&ep) == EXCEPTION_CONTINUE_EXECUTION;
    return false;
}

bool stack_overflow(uint64_t addr, uint64_t rsp) {
    uint64_t low = 0, high = 0;
    if (!thread_stack_bounds(GetCurrentThread(), &low, &high)) return false;
    const uint64_t reach = 0x10000;             // the guard, and what a frame may skip
    return addr + reach >= low && addr < low + 0x1000 && rsp < low + reach && rsp + reach >= low;
}

void describe(int sig, siginfo_t* si, ucontext_t* uc, EXCEPTION_RECORD* r, CONTEXT* cx) {
    memset(r, 0, sizeof *r);
    r->ExceptionAddress = reinterpret_cast<void*>(cx->Rip);
    const uint64_t trap = trap_number(uc);
    switch (sig) {
        case SIGSEGV:
        case SIGBUS: {
            const uint64_t err = trap_error(uc);
            // A general protection fault has no address: Windows gives a read of -1.
            const bool page = trap == 14 /* #PF */ || trap == 12 /* T_PAGEFLT */;
            const uint64_t addr = page ? reinterpret_cast<uint64_t>(si->si_addr) : ~0ull;
            r->ExceptionCode = stack_overflow(addr, cx->Rsp) ? EXCEPTION_STACK_OVERFLOW : EXCEPTION_ACCESS_VIOLATION;
            r->NumberParameters = 2;
            r->ExceptionInformation[0] = !page ? 0 : err & 16 ? 8 : err & 2 ? 1 : 0;
            r->ExceptionInformation[1] = addr;
            break;
        }
        case SIGILL: r->ExceptionCode = EXCEPTION_ILLEGAL_INSTRUCTION; break;
        case SIGTRAP:
            if (si->si_code == TRAP_TRACE) {
                r->ExceptionCode = EXCEPTION_SINGLE_STEP;
            } else {
                r->ExceptionCode = EXCEPTION_BREAKPOINT;        // Windows reports the int3 itself, not what follows it
                cx->Rip -= 1;
                r->ExceptionAddress = reinterpret_cast<void*>(cx->Rip);
                r->NumberParameters = 1;
            }
            break;
        case SIGFPE:
            switch (si->si_code) {
                case FPE_INTDIV: r->ExceptionCode = EXCEPTION_INT_DIVIDE_BY_ZERO; break;
                case FPE_INTOVF: r->ExceptionCode = EXCEPTION_INT_OVERFLOW; break;
                case FPE_FLTDIV: r->ExceptionCode = EXCEPTION_FLT_DIVIDE_BY_ZERO; break;
                case FPE_FLTOVF: r->ExceptionCode = EXCEPTION_FLT_OVERFLOW; break;
                case FPE_FLTUND: r->ExceptionCode = EXCEPTION_FLT_UNDERFLOW; break;
                case FPE_FLTRES: r->ExceptionCode = EXCEPTION_FLT_INEXACT_RESULT; break;
                default: r->ExceptionCode = EXCEPTION_FLT_INVALID_OPERATION; break;
            }
            break;
        default: r->ExceptionCode = EXCEPTION_NONCONTINUABLE_EXCEPTION; break;
    }
}

void on_signal(int sig, siginfo_t* si, void* p) {
    const int saved_errno = errno;
    const DWORD saved_error = GetLastError();
    auto* uc = static_cast<ucontext_t*>(p);
    CONTEXT cx;
    load_context(&cx, uc);
    if (sig == SIGUSR2) {
        on_suspend_signal(cx);
        errno = saved_errno;
        return;
    }
    EXCEPTION_RECORD r;
    describe(sig, si, uc, &r, &cx);
    EXCEPTION_POINTERS ep{&r, &cx};
    if (!vectored(&ep) && !frames(r, cx)) die(r, cx);
    store_context(uc, &cx);
    SetLastError(saved_error);
    errno = saved_errno;
}

// Before main, so that every fault of the runtime's own start is seen too.
struct Install {
    Install() {
        struct sigaction sa {};
        sa.sa_sigaction = on_signal;
        sa.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_NODEFER | SA_RESTART;
        sigemptyset(&sa.sa_mask);
        for (int s : {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGTRAP, SIGUSR2}) sigaction(s, &sa, nullptr);
        fault_thread_setup();
    }
};
const Install g_install;

}  // namespace

void fault_thread_setup() {
    // The thread-local variables the handler uses exist from here on: on the PS5 the first use of one allocates.
    // Only touched: a thread from elsewhere gets here on its first use of the layer, which may be inside a __try.
    __asm__ volatile("" ::"r"(&t_guard), "r"(&t_info), "r"(GetLastError()) : "memory");
    if (t_signal_stack) return;
    void* p = mmap(nullptr, kSignalStack, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (p == MAP_FAILED) return;
    stack_t ss{};
    ss.ss_sp = static_cast<decltype(ss.ss_sp)>(p);
    ss.ss_size = kSignalStack;
    if (sigaltstack(&ss, nullptr) != 0) { munmap(p, kSignalStack); return; }
    t_signal_stack = p;
}
void fault_thread_teardown() {
    if (!t_signal_stack) return;
    stack_t ss{};
    ss.ss_flags = SS_DISABLE;
    ss.ss_size = kSignalStack;
    sigaltstack(&ss, nullptr);
    munmap(t_signal_stack, kSignalStack);
    t_signal_stack = nullptr;
}

Guard::Guard() : prev(t_guard) { t_guard = this; }
Guard::~Guard() { t_guard = prev; }
EXCEPTION_POINTERS* guard_info() { return t_info; }
bool guard_filter(int disposition) {
    if (disposition == EXCEPTION_EXECUTE_HANDLER) return true;
    // Not this block's. CONTINUE_EXECUTION can't be served: the frames of the fault are gone.
    const EXCEPTION_POINTERS ep = *t_info;
    const EXCEPTION_RECORD r = *ep.ExceptionRecord;
    const CONTEXT cx = *ep.ContextRecord;
    frames(r, cx);
    die(r, cx);
}

}  // namespace nxwin

using namespace nxwin;

PVOID AddVectoredExceptionHandler(ULONG first, PVECTORED_EXCEPTION_HANDLER fn) {
    auto* v = new Vectored{fn};
    pthread_mutex_lock(&g_vectored_mu);
    const int lo = g_first.load(), hi = g_last.load();
    bool ok = true;
    if (first && lo > 0) {
        g_vectored[lo - 1].store(v, std::memory_order_release);
        g_first.store(lo - 1, std::memory_order_release);
    } else if (!first && hi < 2 * kMaxHandlers) {
        g_vectored[hi].store(v, std::memory_order_release);
        g_last.store(hi + 1, std::memory_order_release);
    } else {
        ok = false;
    }
    pthread_mutex_unlock(&g_vectored_mu);
    if (ok) return v;
    delete v;
    SetLastError(ERROR_NOT_ENOUGH_MEMORY);
    return nullptr;
}
ULONG RemoveVectoredExceptionHandler(PVOID h) {
    ULONG found = 0;
    pthread_mutex_lock(&g_vectored_mu);
    for (auto& s : g_vectored)
        if (h && s.load() == h) { s.store(nullptr); found = 1; }        // not freed: a fault may be going through it
    int lo = g_first.load(), hi = g_last.load();
    while (lo < kMaxHandlers && !g_vectored[lo].load()) ++lo;
    while (hi > kMaxHandlers && !g_vectored[hi - 1].load()) --hi;
    g_first.store(lo);
    g_last.store(hi);
    pthread_mutex_unlock(&g_vectored_mu);
    return found;
}
LPTOP_LEVEL_EXCEPTION_FILTER SetUnhandledExceptionFilter(LPTOP_LEVEL_EXCEPTION_FILTER fn) { return g_unhandled.exchange(fn); }

void RaiseException(DWORD code, DWORD flags, DWORD n, const ULONG_PTR* args) {
    EXCEPTION_RECORD r{};
    CONTEXT cx;
    RtlCaptureContext(&cx);
    r.ExceptionCode = code;
    r.ExceptionFlags = flags & EXCEPTION_NONCONTINUABLE;
    r.ExceptionAddress = __builtin_return_address(0);
    r.NumberParameters = args ? (n < EXCEPTION_MAXIMUM_PARAMETERS ? n : EXCEPTION_MAXIMUM_PARAMETERS) : 0;
    for (DWORD i = 0; i < r.NumberParameters; ++i) r.ExceptionInformation[i] = args[i];
    EXCEPTION_POINTERS ep{&r, &cx};
    if (!vectored(&ep) && !frames(r, cx)) die(r, cx);
    if (r.ExceptionFlags & EXCEPTION_NONCONTINUABLE) die(r, cx);
}

// The caller's registers as they are when this returns.
__attribute__((naked)) void RtlCaptureContext(CONTEXT*) {
#define O(f) [f] "i"(offsetof(CONTEXT, f))
    __asm__(
        "movl %[flags], %c[ContextFlags](%%rdi)\n"
        "stmxcsr %c[MxCsr](%%rdi)\n"
        "movq %%rax, %c[Rax](%%rdi)\n movq %%rcx, %c[Rcx](%%rdi)\n movq %%rdx, %c[Rdx](%%rdi)\n movq %%rbx, %c[Rbx](%%rdi)\n"
        "movq %%rbp, %c[Rbp](%%rdi)\n movq %%rsi, %c[Rsi](%%rdi)\n movq %%rdi, %c[Rdi](%%rdi)\n movq %%r8, %c[R8](%%rdi)\n"
        "movq %%r9, %c[R9](%%rdi)\n movq %%r10, %c[R10](%%rdi)\n movq %%r11, %c[R11](%%rdi)\n movq %%r12, %c[R12](%%rdi)\n"
        "movq %%r13, %c[R13](%%rdi)\n movq %%r14, %c[R14](%%rdi)\n movq %%r15, %c[R15](%%rdi)\n"
        "leaq 8(%%rsp), %%rax\n movq %%rax, %c[Rsp](%%rdi)\n movq (%%rsp), %%rax\n movq %%rax, %c[Rip](%%rdi)\n"
        "pushfq\n popq %%rax\n movl %%eax, %c[EFlags](%%rdi)\n"
        "movaps %%xmm0, %c[Xmm0](%%rdi)\n movaps %%xmm1, 16+%c[Xmm0](%%rdi)\n movaps %%xmm2, 32+%c[Xmm0](%%rdi)\n"
        "movaps %%xmm3, 48+%c[Xmm0](%%rdi)\n movaps %%xmm4, 64+%c[Xmm0](%%rdi)\n movaps %%xmm5, 80+%c[Xmm0](%%rdi)\n"
        "movaps %%xmm6, 96+%c[Xmm0](%%rdi)\n movaps %%xmm7, 112+%c[Xmm0](%%rdi)\n movaps %%xmm8, 128+%c[Xmm0](%%rdi)\n"
        "movaps %%xmm9, 144+%c[Xmm0](%%rdi)\n movaps %%xmm10, 160+%c[Xmm0](%%rdi)\n movaps %%xmm11, 176+%c[Xmm0](%%rdi)\n"
        "movaps %%xmm12, 192+%c[Xmm0](%%rdi)\n movaps %%xmm13, 208+%c[Xmm0](%%rdi)\n movaps %%xmm14, 224+%c[Xmm0](%%rdi)\n"
        "movaps %%xmm15, 240+%c[Xmm0](%%rdi)\n"
        "ret\n"
        :: [flags] "i"(CONTEXT_FULL), O(ContextFlags), O(MxCsr), O(Rax), O(Rcx), O(Rdx), O(Rbx), O(Rsp), O(Rbp), O(Rsi), O(Rdi), O(R8),
           O(R9), O(R10), O(R11), O(R12), O(R13), O(R14), O(R15), O(Rip), O(EFlags), O(Xmm0));
#undef O
}
