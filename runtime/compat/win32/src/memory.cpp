// SPDX-License-Identifier: GPL-3.0-or-later
// VirtualAlloc and file mappings over the host's memory calls.
//
// Windows works in 4 KiB pages. The PS5's pages are 16 KiB, so the layer keeps the state and protection of every 4 KiB page itself and gives
// each host page the widest protection any of its 4 KiB pages asks for. Code that relies on a fault (the write tracker) has to work in host
// pages: host_page_size() (nxwin_host.h) says how large they are. NXWIN_HOST_PAGE=16384 makes a Linux build behave the same way.
#include "nxwin.h"
#include "nxwin_host.h"

#include <sys/mman.h>

#include <algorithm>
#include <map>
#include <memory>
#include <mutex>

namespace nxwin {
namespace {

constexpr uint64_t kPage = 0x1000, kGranularity = 0x10000;
uint64_t down(uint64_t v, uint64_t a) { return v & ~(a - 1); }
uint64_t up(uint64_t v, uint64_t a) { return (v + a - 1) & ~(a - 1); }

// A page's byte: 0 reserved, else committed with the protection number below.
enum : uint8_t { kReserved = 0, kNoAccess, kR, kRW, kX, kRX, kRWX };
uint8_t code_of(DWORD p) {
    switch (p & 0xff) {
        case PAGE_READONLY: return kR;
        case PAGE_READWRITE: case PAGE_WRITECOPY: return kRW;
        case PAGE_EXECUTE: return kX;
        case PAGE_EXECUTE_READ: return kRX;
        case PAGE_EXECUTE_READWRITE: case PAGE_EXECUTE_WRITECOPY: return kRWX;
        case PAGE_NOACCESS: return kNoAccess;
        default: return kReserved;       // not a protection
    }
}
DWORD protect_of(uint8_t c) {
    static constexpr DWORD k[] = {0, PAGE_NOACCESS, PAGE_READONLY, PAGE_READWRITE, PAGE_EXECUTE, PAGE_EXECUTE_READ, PAGE_EXECUTE_READWRITE};
    return k[c];
}
int host_prot(uint8_t c) {
    static constexpr int k[] = {PROT_NONE, PROT_NONE, PROT_READ, PROT_READ | PROT_WRITE, PROT_READ | PROT_EXEC, PROT_READ | PROT_EXEC,
                                PROT_READ | PROT_WRITE | PROT_EXEC};
    return k[c];
}

struct SectionObject : Object {
    host::Section* mem = nullptr;
    uint64_t size = 0;
    uint8_t prot = kRW;
    std::vector<uint8_t> committed;      // per 4 KiB page
    std::vector<bool> backed;            // per kSectionUnit: the host has given it memory
    SectionObject() : Object(Kind::Section) {}
    ~SectionObject() override { if (mem) host::section_destroy(mem); }
};

struct Region {
    uint64_t base = 0, size = 0;
    DWORD alloc_protect = 0;
    std::vector<uint8_t> page;           // private memory: state and protection; a view: protection once its section page is committed
    std::vector<bool> backed;            // private memory, per host page: the host has given it memory
    SectionObject* section = nullptr;
    uint64_t offset = 0;                 // of a view in its section
    bool is_committed(uint64_t p) const { return section ? section->committed[offset / kPage + p] != 0 : page[p] != kReserved; }
    uint8_t code(uint64_t p) const { return is_committed(p) ? page[p] : uint8_t{kReserved}; }
};

// The table. Protection changes are frequent (the write tracker), so they take its lock shared and serialise on g_stripes below;
// everything that adds, removes, commits or decommits takes it exclusive.
SRWLOCK g_table = SRWLOCK_INIT;
std::map<uint64_t, std::unique_ptr<Region>>& regions() { static auto* m = new std::map<uint64_t, std::unique_ptr<Region>>; return *m; }
// Two threads may change different 4 KiB pages of one host page, or the same page: the table entry and the host's protection change together
// under the stripe of the 2 MiB block the pages lie in. A range takes its stripes in index order.
constexpr uint64_t kStripes = 64;
SRWLOCK g_stripes[kStripes];
struct StripeLock {
    uint64_t mask = 0;
    StripeLock(uint64_t lo, uint64_t hi) {
        const uint64_t a = lo >> 21, b = (hi - 1) >> 21;
        if (b - a >= kStripes) mask = ~uint64_t{0};
        else for (uint64_t i = a; i <= b; ++i) mask |= uint64_t{1} << (i % kStripes);
        for (uint64_t i = 0; i < kStripes; ++i) if (mask >> i & 1) AcquireSRWLockExclusive(&g_stripes[i]);
    }
    ~StripeLock() { for (uint64_t i = 0; i < kStripes; ++i) if (mask >> i & 1) ReleaseSRWLockExclusive(&g_stripes[i]); }
};
struct TableShared {
    TableShared() { AcquireSRWLockShared(&g_table); }
    ~TableShared() { ReleaseSRWLockShared(&g_table); }
};
struct TableExclusive {
    TableExclusive() { AcquireSRWLockExclusive(&g_table); }
    ~TableExclusive() { ReleaseSRWLockExclusive(&g_table); }
};

Region* find_region(uint64_t a) {
    auto& m = regions();
    auto it = m.upper_bound(a);
    if (it == m.begin()) return nullptr;
    Region* r = std::prev(it)->second.get();
    return a < r->base + r->size ? r : nullptr;
}

// Gives the host pages over 4 KiB pages [first, end) of a region the protection the table asks for.
bool apply(Region& r, uint64_t first, uint64_t end) {
    const uint64_t hp = host_page_size() / kPage, n = r.size / kPage;
    const auto backed = [&](uint64_t h) { return r.section ? r.section->backed[(r.offset + h * kPage) / host::kSectionUnit] : r.backed[h / hp]; };
    first = down(first, hp);
    end = std::min(up(end, hp), up(n, hp));
    auto want = [&](uint64_t h) {
        int prot = PROT_NONE;
        for (uint64_t p = h; p < std::min(h + hp, n); ++p) prot |= host_prot(r.code(p));
        return prot;
    };
    for (uint64_t h = first; h < end;) {
        const int prot = want(h);
        const bool has = backed(h);
        uint64_t q = h + hp;
        while (q < end && backed(q) == has && want(q) == prot) q += hp;
        if (has && !host::protect(reinterpret_cast<void*>(r.base + h * kPage), (q - h) * kPage, prot)) return false;
        h = q;
    }
    return true;
}

// Host memory under private pages [first, end). The host page's own protection is set by apply() afterwards.
bool back(Region& r, uint64_t first, uint64_t end) {
    const uint64_t hp = host_page_size() / kPage;
    for (uint64_t h = first / hp; h < up(end, hp) / hp;) {
        if (r.backed[h]) { ++h; continue; }
        uint64_t q = h;
        while (q < up(end, hp) / hp && !r.backed[q]) ++q;
        if (!host::commit(reinterpret_cast<void*>(r.base + h * hp * kPage), (q - h) * hp * kPage, PROT_READ | PROT_WRITE)) return false;
        for (uint64_t i = h; i < q; ++i) r.backed[i] = true;
        h = q;
    }
    return true;
}

// Host memory under bytes [lo, hi) of a section.
bool back(SectionObject& s, uint64_t lo, uint64_t hi) {
    const uint64_t last = up(hi, host::kSectionUnit) / host::kSectionUnit;
    for (uint64_t u = lo / host::kSectionUnit; u < last;) {
        if (s.backed[u]) { ++u; continue; }
        uint64_t q = u;
        while (q < last && !s.backed[q]) ++q;
        const uint64_t a = u * host::kSectionUnit;
        if (!host::section_commit(s.mem, a, std::min(q * host::kSectionUnit, s.size) - a)) return false;
        for (; u < q; ++u) s.backed[u] = true;
    }
    return true;
}

bool commit_pages(Region& r, uint64_t first, uint64_t end, uint8_t code) {
    if (r.section) {
        auto& c = r.section->committed;
        const uint64_t off = r.offset / kPage;
        if (!back(*r.section, (off + first) * kPage, (off + end) * kPage)) return false;
        std::fill(c.begin() + static_cast<ptrdiff_t>(off + first), c.begin() + static_cast<ptrdiff_t>(off + end), uint8_t{1});
        std::fill(r.page.begin() + static_cast<ptrdiff_t>(first), r.page.begin() + static_cast<ptrdiff_t>(end), code);
        // Committing goes for the section: every view of these pages can now use them.
        for (auto& [base, v] : regions()) {
            if (v->section != r.section) continue;
            const uint64_t vo = v->offset / kPage, lo = std::max(off + first, vo), hi = std::min(off + end, vo + v->size / kPage);
            if (lo < hi && !apply(*v, lo - vo, hi - vo)) return false;
        }
        return true;
    }
    if (!back(r, first, end)) return false;
    const uint64_t hp = host_page_size() / kPage;
    if (hp > 1) {
        // A page committed beside older ones shares their host page: what a decommit left there is cleared here, as Windows gives zeroed pages.
        for (uint64_t p = first; p < end; ++p) {
            if (r.page[p] != kReserved) continue;
            const uint64_t h = down(p, hp);
            bool shared = false;
            for (uint64_t i = h; i < std::min(h + hp, r.size / kPage); ++i) shared |= r.page[i] != kReserved;
            if (!shared) continue;
            host::protect(reinterpret_cast<void*>(r.base + h * kPage), hp * kPage, PROT_READ | PROT_WRITE);
            std::memset(reinterpret_cast<void*>(r.base + p * kPage), 0, kPage);
        }
    }
    std::fill(r.page.begin() + static_cast<ptrdiff_t>(first), r.page.begin() + static_cast<ptrdiff_t>(end), code);
    return apply(r, first, end);
}

LPVOID fail(DWORD e) { SetLastError(e); return nullptr; }

}  // namespace

size_t host_page_size() {
    static const size_t n = [] {
        size_t v = host::page();
        if (const char* e = std::getenv("NXWIN_HOST_PAGE")) {
            const size_t want = std::strtoull(e, nullptr, 0);
            if (want > v && want <= kGranularity && !(want & (want - 1))) v = want;
        }
        return v;
    }();
    return n;
}

}  // namespace nxwin

using namespace nxwin;

LPVOID VirtualAlloc(LPVOID addr, SIZE_T size, DWORD type, DWORD protect) {
    const uint8_t code = code_of(protect);
    if (!size || code == kReserved || !(type & (MEM_RESERVE | MEM_COMMIT))) return fail(ERROR_INVALID_PARAMETER);
    uint64_t a = reinterpret_cast<uint64_t>(addr);
    if ((type & MEM_RESERVE) || !a) {
        const uint64_t base = down(a, kGranularity);
        const uint64_t bytes = up(a - base + size, kPage), span = up(bytes, host_page_size());
        auto r = std::make_unique<Region>();
        r->size = bytes;
        r->alloc_protect = protect;
        r->page.assign(bytes / kPage, uint8_t{kReserved});
        r->backed.assign(span / host_page_size(), false);
        TableExclusive lk;
        if (base) {
            for (uint64_t p = base;;) {          // free of our own regions, then of anything else (the host refuses)
                auto it = regions().lower_bound(p);
                if (find_region(p) || (it != regions().end() && it->first < base + span)) return fail(ERROR_INVALID_ADDRESS);
                break;
            }
            if (!host::reserve_at(reinterpret_cast<void*>(base), span)) return fail(ERROR_INVALID_ADDRESS);
            r->base = base;
        } else {
            void* p = host::reserve(span, kGranularity);
            if (!p) return fail(ERROR_NOT_ENOUGH_MEMORY);
            r->base = reinterpret_cast<uint64_t>(p);
        }
        Region* raw = r.get();
        regions()[raw->base] = std::move(r);
        if ((type & MEM_COMMIT) && !commit_pages(*raw, 0, bytes / kPage, code)) {
            host::release(reinterpret_cast<void*>(raw->base), span);
            regions().erase(raw->base);
            return fail(ERROR_COMMITMENT_LIMIT);
        }
        return reinterpret_cast<LPVOID>(regions().find(base ? base : raw->base)->first);
    }
    TableExclusive lk;
    Region* r = find_region(a);
    const uint64_t lo = down(a, kPage), hi = up(a + size, kPage);
    if (!r || hi > r->base + r->size) return fail(ERROR_INVALID_ADDRESS);
    if (!commit_pages(*r, (lo - r->base) / kPage, (hi - r->base) / kPage, code)) return fail(ERROR_COMMITMENT_LIMIT);
    return reinterpret_cast<LPVOID>(lo);
}

BOOL VirtualFree(LPVOID addr, SIZE_T size, DWORD type) {
    const uint64_t a = reinterpret_cast<uint64_t>(addr);
    TableExclusive lk;
    Region* r = find_region(a);
    if (!r || r->section) { SetLastError(r ? ERROR_INVALID_PARAMETER : ERROR_INVALID_ADDRESS); return FALSE; }
    const uint64_t hp = host_page_size();
    if (type == MEM_RELEASE) {
        if (size || a != r->base) { SetLastError(size ? ERROR_INVALID_PARAMETER : ERROR_INVALID_ADDRESS); return FALSE; }
        const bool ok = host::release(addr, up(r->size, hp));
        regions().erase(a);
        return ok;
    }
    if (type != MEM_DECOMMIT) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    uint64_t lo = down(a, kPage), hi = up(a + size, kPage);
    if (!size) {
        if (a != r->base) { SetLastError(ERROR_INVALID_ADDRESS); return FALSE; }
        hi = r->base + r->size;
    }
    if (hi > r->base + r->size) { SetLastError(ERROR_INVALID_ADDRESS); return FALSE; }
    const uint64_t first = (lo - r->base) / kPage, end = (hi - r->base) / kPage, hpp = hp / kPage, n = r->size / kPage;
    std::fill(r->page.begin() + static_cast<ptrdiff_t>(first), r->page.begin() + static_cast<ptrdiff_t>(end), uint8_t{kReserved});
    // Host pages with nothing committed left go back; the others keep their memory (cleared when a page is committed again).
    for (uint64_t h = first / hpp; h < up(end, hpp) / hpp;) {
        auto empty = [&](uint64_t i) {
            if (!r->backed[i]) return false;
            for (uint64_t p = i * hpp; p < std::min((i + 1) * hpp, n); ++p) if (r->page[p] != kReserved) return false;
            return true;
        };
        if (!empty(h)) { ++h; continue; }
        uint64_t q = h;
        while (q < up(end, hpp) / hpp && empty(q)) r->backed[q++] = false;
        if (!host::decommit(reinterpret_cast<void*>(r->base + h * hp), (q - h) * hp)) { SetLastError(ERROR_INVALID_ADDRESS); return FALSE; }
        h = q;
    }
    return apply(*r, first, end);
}

BOOL VirtualProtect(LPVOID addr, SIZE_T size, DWORD protect, DWORD* old) {
    const uint8_t code = code_of(protect);
    if (!size || code == kReserved || !old) { SetLastError(old ? ERROR_INVALID_PARAMETER : ERROR_NOACCESS); return FALSE; }
    const uint64_t a = reinterpret_cast<uint64_t>(addr), lo = down(a, kPage), hi = up(a + size, kPage);
    TableShared lk;
    Region* r = find_region(lo);
    if (!r) {                       // memory of the program itself (a table made read-only, a patched page)
        uint64_t s = 0, e = 0;
        int prot = 0;
        bool mapped = false;
        if (!host::query(addr, &s, &e, &prot, &mapped) || !mapped) { SetLastError(ERROR_INVALID_ADDRESS); return FALSE; }
        *old = !(prot & PROT_READ) ? PAGE_NOACCESS : prot & PROT_EXEC ? (prot & PROT_WRITE ? PAGE_EXECUTE_READWRITE : PAGE_EXECUTE_READ)
                                                                     : (prot & PROT_WRITE ? PAGE_READWRITE : PAGE_READONLY);
        const uint64_t hp = host::page();
        const bool ok = host::protect(reinterpret_cast<void*>(down(lo, hp)), up(hi, hp) - down(lo, hp), host_prot(code));
        if (!ok) SetLastError(ERROR_INVALID_ADDRESS);
        return ok;
    }
    if (hi > r->base + r->size) { SetLastError(ERROR_INVALID_ADDRESS); return FALSE; }
    const uint64_t first = (lo - r->base) / kPage, end = (hi - r->base) / kPage;
    StripeLock st(lo, hi);
    for (uint64_t p = first; p < end; ++p)
        if (!r->is_committed(p)) { SetLastError(ERROR_INVALID_ADDRESS); return FALSE; }
    *old = protect_of(r->page[first]);
    std::fill(r->page.begin() + static_cast<ptrdiff_t>(first), r->page.begin() + static_cast<ptrdiff_t>(end), code);
    if (!apply(*r, first, end)) { SetLastError(ERROR_INVALID_ADDRESS); return FALSE; }
    return TRUE;
}

SIZE_T VirtualQuery(LPCVOID addr, MEMORY_BASIC_INFORMATION* mbi, SIZE_T size) {
    if (size < sizeof *mbi) { SetLastError(24 /* ERROR_BAD_LENGTH */); return 0; }
    const uint64_t a = down(reinterpret_cast<uint64_t>(addr), kPage);
    *mbi = {};
    mbi->BaseAddress = reinterpret_cast<PVOID>(a);
    uint64_t next_region = ~uint64_t{0};
    {
        TableShared lk;
        if (Region* r = find_region(a)) {
            const uint64_t p = (a - r->base) / kPage, n = r->size / kPage;
            const uint8_t c = r->code(p);
            uint64_t q = p + 1;
            while (q < n && r->code(q) == c) ++q;
            mbi->AllocationBase = reinterpret_cast<PVOID>(r->base);
            mbi->AllocationProtect = r->alloc_protect;
            mbi->RegionSize = (q - p) * kPage;
            mbi->State = c == kReserved ? MEM_RESERVE : MEM_COMMIT;
            mbi->Protect = protect_of(c);
            mbi->Type = r->section ? MEM_MAPPED : MEM_PRIVATE;
            return sizeof *mbi;
        }
        auto it = regions().upper_bound(a);
        if (it != regions().end()) next_region = it->first;
    }
    constexpr uint64_t kUserEnd = 0x7fffffff0000ull;
    if (a >= kUserEnd) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }
    uint64_t s = 0, e = 0;
    int prot = 0;
    bool mapped = false;
    if (!host::query(reinterpret_cast<void*>(a), &s, &e, &prot, &mapped)) { mapped = false; e = kUserEnd; }
    e = std::min({e, next_region, kUserEnd});
    mbi->RegionSize = e > a ? e - a : kPage;
    if (!mapped) {
        mbi->State = MEM_FREE;
        mbi->Protect = PAGE_NOACCESS;
        return sizeof *mbi;
    }
    mbi->AllocationBase = reinterpret_cast<PVOID>(s);
    mbi->State = MEM_COMMIT;
    mbi->Type = MEM_PRIVATE;
    mbi->Protect = !(prot & PROT_READ) ? PAGE_NOACCESS : prot & PROT_EXEC ? (prot & PROT_WRITE ? PAGE_EXECUTE_READWRITE : PAGE_EXECUTE_READ)
                                                                         : (prot & PROT_WRITE ? PAGE_READWRITE : PAGE_READONLY);
    mbi->AllocationProtect = mbi->Protect;
    return sizeof *mbi;
}

// Pagefile-backed sections only. A mapping of a file is refused: the runtime then reads the file.
HANDLE CreateFileMappingW(HANDLE file, LPSECURITY_ATTRIBUTES, DWORD protect, DWORD size_hi, DWORD size_lo, LPCWSTR) {
    if (file != INVALID_HANDLE_VALUE) return fail(ERROR_NOT_SUPPORTED);
    const uint64_t size = up(uint64_t{size_hi} << 32 | size_lo, kGranularity);
    const uint8_t code = code_of(protect);
    if (!size || code == kReserved) return fail(ERROR_INVALID_PARAMETER);
    auto* s = new SectionObject;
    s->size = size;
    s->prot = code;
    s->mem = host::section_create(size);
    if (!s->mem) { release(s); return fail(ERROR_COMMITMENT_LIMIT); }
    s->backed.assign(up(size, host::kSectionUnit) / host::kSectionUnit, false);
    s->committed.assign(size / kPage, protect & SEC_RESERVE ? uint8_t{0} : uint8_t{1});
    if (!(protect & SEC_RESERVE) && !back(*s, 0, size)) { release(s); return fail(ERROR_COMMITMENT_LIMIT); }
    return static_cast<Object*>(s);
}
LPVOID MapViewOfFileEx(HANDLE map, DWORD access, DWORD off_hi, DWORD off_lo, SIZE_T size, LPVOID at) {
    auto* s = static_cast<SectionObject*>(object_of(map, Kind::Section));
    if (!s) return nullptr;
    const uint64_t off = uint64_t{off_hi} << 32 | off_lo, a = reinterpret_cast<uint64_t>(at);
    if (off % kGranularity) return fail(1132 /* ERROR_MAPPED_ALIGNMENT */);
    if (a % kGranularity) return fail(1132);
    if (off >= s->size) return fail(ERROR_INVALID_PARAMETER);
    const uint64_t bytes = size ? up(size, kPage) : s->size - off;
    if (bytes > s->size - off) return fail(ERROR_ACCESS_DENIED);
    const uint64_t span = up(bytes, host_page_size());
    const bool w = (access & FILE_MAP_WRITE) != 0, x = (access & FILE_MAP_EXECUTE) != 0;
    const uint8_t code = w ? (x ? kRWX : kRW) : (x ? kRX : kR);
    if (w && s->prot == kR) return fail(ERROR_ACCESS_DENIED);
    auto r = std::make_unique<Region>();
    r->size = bytes;
    r->alloc_protect = protect_of(code);
    r->page.assign(bytes / kPage, code);
    r->section = s;
    r->offset = off;
    TableExclusive lk;
    void* p = at;
    if (at) {
        auto it = regions().lower_bound(a);
        if (find_region(a) || (it != regions().end() && it->first < a + span) || !host::reserve_at(at, span)) return fail(ERROR_INVALID_ADDRESS);
    } else if (!(p = host::reserve(span, kGranularity))) {
        return fail(ERROR_NOT_ENOUGH_MEMORY);
    }
    if (!host::section_map(s->mem, off, span, p)) {
        host::release(p, span);
        return fail(ERROR_NOT_ENOUGH_MEMORY);
    }
    r->base = reinterpret_cast<uint64_t>(p);
    retain(s);
    Region* raw = r.get();
    regions()[raw->base] = std::move(r);
    apply(*raw, 0, bytes / kPage);
    return p;
}
LPVOID MapViewOfFile(HANDLE map, DWORD access, DWORD off_hi, DWORD off_lo, SIZE_T size) { return MapViewOfFileEx(map, access, off_hi, off_lo, size, nullptr); }
BOOL UnmapViewOfFile(LPCVOID view) {
    TableExclusive lk;
    Region* r = find_region(reinterpret_cast<uint64_t>(view));       // any address inside the view will do
    if (!r || !r->section) { SetLastError(ERROR_INVALID_ADDRESS); return FALSE; }
    SectionObject* s = r->section;
    host::section_unmap(s->mem, reinterpret_cast<void*>(r->base));
    host::release(reinterpret_cast<void*>(r->base), up(r->size, host_page_size()));
    regions().erase(r->base);
    release(s);
    return TRUE;
}
BOOL FlushViewOfFile(LPCVOID, SIZE_T) { return TRUE; }
BOOL FlushInstructionCache(HANDLE, LPCVOID, SIZE_T) { return TRUE; }

// This process's own memory only: a copy that stops at the first page it may not read (or write).
static BOOL guarded_copy(void* d, const void* s, SIZE_T n) {
    __try { std::memcpy(d, s, n); } __except (EXCEPTION_EXECUTE_HANDLER) { SetLastError(299 /* ERROR_PARTIAL_COPY */); return FALSE; }
    return TRUE;
}
BOOL ReadProcessMemory(HANDLE, LPCVOID addr, LPVOID buf, SIZE_T size, SIZE_T* got) {
    const BOOL ok = guarded_copy(buf, addr, size);
    if (got) *got = ok ? size : 0;
    return ok;
}
BOOL WriteProcessMemory(HANDLE, LPVOID addr, LPCVOID buf, SIZE_T size, SIZE_T* put) {
    const BOOL ok = guarded_copy(addr, buf, size);
    if (put) *put = ok ? size : 0;
    return ok;
}
BOOL IsBadReadPtr(const void* p, UINT_PTR n) {
    for (uint64_t a = reinterpret_cast<uint64_t>(p), end = a + n; a < end;) {
        MEMORY_BASIC_INFORMATION m;
        if (!VirtualQuery(reinterpret_cast<void*>(a), &m, sizeof m) || m.State != MEM_COMMIT || (m.Protect & 0xff) == PAGE_NOACCESS) return TRUE;
        a = reinterpret_cast<uint64_t>(m.BaseAddress) + m.RegionSize;
    }
    return FALSE;
}
