// SPDX-License-Identifier: GPL-3.0-or-later
// Strings, environment, ini files, time, libraries, process memory, and the calls that have nothing to answer here.
#include "nxwin.h"
#include <bcrypt.h>
#include <dbghelp.h>
#include <psapi.h>

#include <cxxabi.h>
#include <fcntl.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>

HRESULT GetThreadDescription(HANDLE h, PWSTR* out);         // threads.cpp

namespace nxwin {

namespace {
constexpr uint32_t kBad = 0xFFFD;
// One code point of UTF-8, kBad (and *ok false) for a malformed one.
uint32_t take(const char*& s, const char* e, bool* ok) {
    const auto b = static_cast<unsigned char>(*s++);
    if (b < 0x80) return b;
    const int n = b >= 0xf0 && b < 0xf5 ? 3 : b >= 0xe0 ? 2 : b >= 0xc2 ? 1 : 0;
    if (!n || b >= 0xf5) { *ok = false; return kBad; }
    uint32_t c = b & (0x3f >> n);
    for (int i = 0; i < n; ++i) {
        if (s == e || (static_cast<unsigned char>(*s) & 0xc0) != 0x80) { *ok = false; return kBad; }
        c = c << 6 | (static_cast<unsigned char>(*s++) & 0x3f);
    }
    static constexpr uint32_t least[] = {0, 0x80, 0x800, 0x10000};
    if (c < least[n] || c > 0x10ffff || (c >= 0xd800 && c < 0xe000)) { *ok = false; return kBad; }
    return c;
}
void put(std::string& o, uint32_t c, bool* ok) {
    if (c > 0x10ffff || (c >= 0xd800 && c < 0xe000)) { *ok = false; c = kBad; }
    if (c < 0x80) { o += static_cast<char>(c); return; }
    if (c < 0x800) { o += static_cast<char>(0xc0 | c >> 6); }
    else {
        if (c < 0x10000) o += static_cast<char>(0xe0 | c >> 12);
        else { o += static_cast<char>(0xf0 | c >> 18); o += static_cast<char>(0x80 | (c >> 12 & 0x3f)); }
        o += static_cast<char>(0x80 | (c >> 6 & 0x3f));
    }
    o += static_cast<char>(0x80 | (c & 0x3f));
}
std::string narrow_checked(const wchar_t* w, size_t n, bool* ok) {
    std::string o;
    o.reserve(n);
    for (size_t i = 0; i < n; ++i) put(o, static_cast<uint32_t>(w[i]), ok);
    return o;
}
std::wstring widen_checked(const char* s, size_t n, bool* ok) {
    std::wstring o;
    o.reserve(n);
    for (const char* e = s + n; s != e;) o += static_cast<wchar_t>(take(s, e, ok));
    return o;
}
template <class C> int give(const std::basic_string<C>& s, C* out, int cap) {
    const int n = static_cast<int>(s.size());
    if (cap == 0) return n;
    if (n > cap) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return 0; }
    std::copy(s.begin(), s.end(), out);
    return n;
}
template <class C> DWORD give_env(const std::basic_string<C>& s, C* buf, DWORD n) {
    if (s.size() + 1 > n) return static_cast<DWORD>(s.size() + 1);
    std::copy(s.c_str(), s.c_str() + s.size() + 1, buf);
    SetLastError(ERROR_SUCCESS);
    return static_cast<DWORD>(s.size());
}
const char* env(const char* name) {
    const char* v = getenv(name);
    if (!v) SetLastError(203 /* ERROR_ENVVAR_NOT_FOUND */);
    return v;
}
std::string trimmed(std::string s) {
    const auto space = [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
    while (!s.empty() && space(s.back())) s.pop_back();
    size_t i = 0;
    while (i < s.size() && space(s[i])) ++i;
    return s.substr(i);
}

char g_system;                              // the address stands for "kernel32.dll" and the like
HMODULE system_module() { return reinterpret_cast<HMODULE>(&g_system); }
HMODULE exe_module() { return reinterpret_cast<HMODULE>(host::image_base(reinterpret_cast<const void*>(&exe_module))); }
bool is_system(const std::string& name) {
    for (const char* s : {"kernel32", "kernel32.dll", "kernelbase", "kernelbase.dll"})
        if (_stricmp(name.c_str(), s) == 0) return true;
    return false;
}
HMODULE module_named(const std::string& name) {
    if (is_system(name)) return system_module();
    SetLastError(ERROR_MOD_NOT_FOUND);
    return nullptr;
}
HMODULE load(const std::string& name) {
    if (is_system(name)) return system_module();
    void* h = host::library_open(host_path(name.c_str()).c_str());
    if (!h) SetLastError(ERROR_MOD_NOT_FOUND);
    return static_cast<HMODULE>(h);
}
}  // namespace

std::string narrow(const wchar_t* w, size_t n) {
    bool ok = true;
    return w ? narrow_checked(w, n == static_cast<size_t>(-1) ? wcslen(w) : n, &ok) : std::string();
}
std::wstring widen(const char* s, size_t n) {
    bool ok = true;
    return s ? widen_checked(s, n == static_cast<size_t>(-1) ? strlen(s) : n, &ok) : std::wstring();
}
std::string host_path(const char* p) {
    std::string s = p ? p : "";
    std::replace(s.begin(), s.end(), '\\', '/');
    if (s.rfind("//?/", 0) == 0) s.erase(0, 4);             // \\?\ : no length limit to lift here
    return s;
}
DWORD error_from_errno(int e) {
    switch (e) {
        case 0: return ERROR_SUCCESS;
        case ENOENT: return ERROR_FILE_NOT_FOUND;
        case ENOTDIR: return ERROR_PATH_NOT_FOUND;
        case EACCES: case EPERM: case EISDIR: case EROFS: return ERROR_ACCESS_DENIED;
        case EBADF: return ERROR_INVALID_HANDLE;
        case ENOMEM: return ERROR_NOT_ENOUGH_MEMORY;
        case EEXIST: return ERROR_FILE_EXISTS;
        case ENOTEMPTY: return ERROR_DIR_NOT_EMPTY;
        case ENOSPC: return ERROR_DISK_FULL;
        case EFAULT: return ERROR_NOACCESS;
        case EINVAL: return ERROR_INVALID_PARAMETER;
        default: return ERROR_INVALID_FUNCTION;
    }
}

}  // namespace nxwin

using namespace nxwin;

// ---- strings ----
int MultiByteToWideChar(UINT, DWORD flags, LPCSTR s, int n, LPWSTR out, int cap) {
    bool ok = true;
    const std::wstring w = widen_checked(s, n < 0 ? strlen(s) + 1 : static_cast<size_t>(n), &ok);
    if (!ok && (flags & MB_ERR_INVALID_CHARS)) { SetLastError(1113 /* ERROR_NO_UNICODE_TRANSLATION */); return 0; }
    return give(w, out, cap);
}
int WideCharToMultiByte(UINT, DWORD flags, LPCWSTR s, int n, LPSTR out, int cap, LPCSTR, LPBOOL used) {
    bool ok = true;
    const std::string t = narrow_checked(s, n < 0 ? wcslen(s) + 1 : static_cast<size_t>(n), &ok);
    if (used) *used = !ok;
    if (!ok && (flags & WC_ERR_INVALID_CHARS)) { SetLastError(1113); return 0; }
    return give(t, out, cap);
}

// ---- environment, ini files ----
DWORD GetEnvironmentVariableA(LPCSTR name, LPSTR buf, DWORD n) {
    const char* v = env(name);
    return v ? give_env(std::string(v), buf, n) : 0;
}
DWORD GetEnvironmentVariableW(LPCWSTR name, LPWSTR buf, DWORD n) {
    const char* v = env(narrow(name).c_str());
    return v ? give_env(widen(v), buf, n) : 0;
}
BOOL SetEnvironmentVariableA(LPCSTR name, LPCSTR value) { return (value ? setenv(name, value, 1) : unsetenv(name)) == 0; }
BOOL SetEnvironmentVariableW(LPCWSTR name, LPCWSTR value) {
    return SetEnvironmentVariableA(narrow(name).c_str(), value ? narrow(value).c_str() : nullptr);
}
DWORD GetPrivateProfileStringA(LPCSTR section, LPCSTR key, LPCSTR def, LPSTR buf, DWORD n, LPCSTR file) {
    std::string value = def ? def : "";
    if (FILE* f = fopen(host_path(file).c_str(), "rb")) {
        char line[1024];
        bool in = false;
        while (fgets(line, sizeof line, f)) {
            const std::string t = trimmed(line);
            if (t.empty() || t[0] == ';') continue;
            if (t[0] == '[') {
                const size_t e = t.find(']');
                in = e != std::string::npos && _stricmp(t.substr(1, e - 1).c_str(), section) == 0;
                continue;
            }
            const size_t eq = t.find('=');
            if (!in || eq == std::string::npos || _stricmp(trimmed(t.substr(0, eq)).c_str(), key) != 0) continue;
            value = trimmed(t.substr(eq + 1));
            if (value.size() >= 2 && (value[0] == '"' || value[0] == '\'') && value.back() == value[0]) value = value.substr(1, value.size() - 2);
            break;
        }
        fclose(f);
    }
    if (!n) return 0;
    if (value.size() > n - 1) value.resize(n - 1);
    memcpy(buf, value.c_str(), value.size() + 1);
    return static_cast<DWORD>(value.size());
}
LANGID GetUserDefaultUILanguage() { return SUBLANG_ENGLISH_US << 10 | LANG_ENGLISH; }
int LCIDToLocaleName(LCID, LPWSTR buf, int n, DWORD) {
    if (n < 6) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return 0; }
    wmemcpy(buf, L"en-US", 6);
    return 6;
}
LONG RegGetValueA(HKEY, LPCSTR, LPCSTR, DWORD, LPDWORD, PVOID, LPDWORD) { return ERROR_FILE_NOT_FOUND; }
LONG RegGetValueW(HKEY, LPCWSTR, LPCWSTR, DWORD, LPDWORD, PVOID, LPDWORD) { return ERROR_FILE_NOT_FOUND; }

int MessageBoxA(HWND, LPCSTR text, LPCSTR title, UINT) {        // no windows: the text goes where the system keeps debug output
    const std::string s = std::string(title ? title : "") + ": " + (text ? text : "") + "\n";
    host::debug_write(s.c_str());
    return 1;                                                   // IDOK
}
int MessageBoxW(HWND w, LPCWSTR text, LPCWSTR title, UINT f) { return MessageBoxA(w, narrow(text).c_str(), narrow(title).c_str(), f); }
void OutputDebugStringA(LPCSTR s) { host::debug_write(s); }

// ---- time ----
BOOL QueryPerformanceCounter(LARGE_INTEGER* v) { v->QuadPart = static_cast<LONGLONG>(now_ns() / 100); return TRUE; }
BOOL QueryPerformanceFrequency(LARGE_INTEGER* v) { v->QuadPart = 10000000; return TRUE; }       // as on Windows
ULONGLONG GetTickCount64() { return now_ns() / 1000000; }
void GetSystemTimePreciseAsFileTime(FILETIME* ft) {
    timespec t;
    clock_gettime(CLOCK_REALTIME, &t);
    const uint64_t v = static_cast<uint64_t>(t.tv_sec) * 10000000 + static_cast<uint64_t>(t.tv_nsec) / 100 + 116444736000000000ull;
    *ft = {static_cast<DWORD>(v), static_cast<DWORD>(v >> 32)};
}
void GetSystemTimeAsFileTime(FILETIME* ft) { GetSystemTimePreciseAsFileTime(ft); }
static void system_time(SYSTEMTIME* st, bool local) {
    timespec t;
    clock_gettime(CLOCK_REALTIME, &t);
    tm x{};
    if (local) localtime_r(&t.tv_sec, &x);
    else gmtime_r(&t.tv_sec, &x);
    *st = {static_cast<WORD>(x.tm_year + 1900), static_cast<WORD>(x.tm_mon + 1), static_cast<WORD>(x.tm_wday), static_cast<WORD>(x.tm_mday),
           static_cast<WORD>(x.tm_hour), static_cast<WORD>(x.tm_min), static_cast<WORD>(x.tm_sec), static_cast<WORD>(t.tv_nsec / 1000000)};
}
void GetLocalTime(SYSTEMTIME* st) { system_time(st, true); }
void GetSystemTime(SYSTEMTIME* st) { system_time(st, false); }
// The offset the system's local time has now, as a zone without daylight saving: which zone it is, and its rules, are not asked.
DWORD GetDynamicTimeZoneInformation(DYNAMIC_TIME_ZONE_INFORMATION* tz) {
    const time_t now = time(nullptr);
    tm local{};
    if (!localtime_r(&now, &local)) return TIME_ZONE_ID_INVALID;
    *tz = {};
    const long hours = local.tm_gmtoff / 3600;
    tz->Bias = static_cast<LONG>(-local.tm_gmtoff / 60);
    if (local.tm_gmtoff == 0) wmemcpy(tz->TimeZoneKeyName, L"UTC", 4);
    else swprintf(tz->TimeZoneKeyName, 128, L"Etc/GMT%+ld", -hours);        // IANA's names count west as positive
    return TIME_ZONE_ID_UNKNOWN;
}
BOOL GetTimeZoneInformationForYear(USHORT, DYNAMIC_TIME_ZONE_INFORMATION* dtz, TIME_ZONE_INFORMATION* tz) {
    *tz = *dtz;
    return TRUE;
}

// ---- modules ----
HMODULE GetModuleHandleA(LPCSTR name) { return name ? module_named(name) : exe_module(); }
HMODULE GetModuleHandleW(LPCWSTR name) { return name ? module_named(narrow(name)) : exe_module(); }
BOOL GetModuleHandleExA(DWORD flags, LPCSTR name, HMODULE* out) {
    *out = flags & GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS ? static_cast<HMODULE>(host::image_base(name)) : GetModuleHandleA(name);
    if (!*out) SetLastError(ERROR_MOD_NOT_FOUND);
    return *out != nullptr;
}
BOOL GetModuleHandleExW(DWORD flags, LPCWSTR name, HMODULE* out) {
    if (flags & GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS) return GetModuleHandleExA(flags, reinterpret_cast<LPCSTR>(name), out);
    *out = GetModuleHandleW(name);
    return *out != nullptr;
}
DWORD GetModuleFileNameA(HMODULE, LPSTR buf, DWORD n) {
    const std::string p = host::exe_path();
    if (p.size() + 1 > n) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return n; }
    memcpy(buf, p.c_str(), p.size() + 1);
    return static_cast<DWORD>(p.size());
}
DWORD GetModuleFileNameW(HMODULE, LPWSTR buf, DWORD n) {
    const std::wstring p = widen(host::exe_path().c_str());
    if (p.size() + 1 > n) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return n; }
    wmemcpy(buf, p.c_str(), p.size() + 1);
    return static_cast<DWORD>(p.size());
}
HMODULE LoadLibraryA(LPCSTR path) { return load(path); }
HMODULE LoadLibraryW(LPCWSTR path) { return load(narrow(path)); }
HMODULE LoadLibraryW(LPCSTR path) { return load(path); }
HMODULE LoadLibraryExW(LPCWSTR path, HANDLE, DWORD) { return load(narrow(path)); }
HMODULE LoadLibraryExW(LPCSTR path, HANDLE, DWORD) { return load(path); }
BOOL FreeLibrary(HMODULE m) {
    if (m && m != system_module() && m != exe_module()) host::library_close(m);
    return TRUE;
}
FARPROC GetProcAddress(HMODULE m, LPCSTR name) {
    void* p = nullptr;
    if (m == system_module()) {
        if (strcmp(name, "GetThreadDescription") == 0) p = reinterpret_cast<void*>(&GetThreadDescription);
        else if (strcmp(name, "SetThreadDescription") == 0) p = reinterpret_cast<void*>(&SetThreadDescription);
    } else if (m && m != exe_module()) {
        p = host::library_symbol(m, name);
    }
    if (!p) SetLastError(ERROR_PROC_NOT_FOUND);
    return reinterpret_cast<FARPROC>(p);
}
PVOID RtlPcToFileHeader(PVOID pc, PVOID* base) { return *base = host::image_base(pc); }
DWORD UnDecorateSymbolName(LPCSTR name, LPSTR out, DWORD n, DWORD) {
    int status = 0;
    char* s = strncmp(name, "_Z", 2) == 0 ? abi::__cxa_demangle(name, nullptr, nullptr, &status) : nullptr;
    if (!s || !n) { free(s); return 0; }
    const size_t len = std::min<size_t>(strlen(s), n - 1);
    memcpy(out, s, len);
    out[len] = 0;
    free(s);
    return static_cast<DWORD>(len);
}

// ---- memory and process figures ----
BOOL GlobalMemoryStatusEx(MEMORYSTATUSEX* ms) {
    uint64_t total = 0, avail = 0;
    host::memory_status(&total, &avail);
    const DWORD len = ms->dwLength;
    *ms = {};
    ms->dwLength = len;
    ms->dwMemoryLoad = total ? static_cast<DWORD>(100 - avail * 100 / total) : 0;
    ms->ullTotalPhys = ms->ullTotalPageFile = total;
    ms->ullAvailPhys = ms->ullAvailPageFile = avail;
    ms->ullTotalVirtual = ms->ullAvailVirtual = uint64_t{1} << 47;
    return TRUE;
}
BOOL GetProcessMemoryInfo(HANDLE, PROCESS_MEMORY_COUNTERS* c, DWORD size) {
    if (size < sizeof *c) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return FALSE; }
    memset(c, 0, size);
    c->cb = size;
    c->WorkingSetSize = c->PeakWorkingSetSize = c->PagefileUsage = c->PeakPagefileUsage = host::resident_bytes();
    if (size >= sizeof(PROCESS_MEMORY_COUNTERS_EX)) reinterpret_cast<PROCESS_MEMORY_COUNTERS_EX*>(c)->PrivateUsage = c->WorkingSetSize;
    return TRUE;
}
BOOL QueryWorkingSetEx(HANDLE, PVOID, DWORD) { SetLastError(ERROR_NOT_SUPPORTED); return FALSE; }
BOOL GetProcessHandleCount(HANDLE, DWORD*) { SetLastError(ERROR_NOT_SUPPORTED); return FALSE; }
DWORD GetGuiResources(HANDLE, DWORD) { return 0; }
HANDLE GetProcessHeap() { return reinterpret_cast<HANDLE>(&g_system); }
LPVOID HeapAlloc(HANDLE, DWORD flags, SIZE_T size) { return flags & HEAP_ZERO_MEMORY ? calloc(1, size ? size : 1) : malloc(size ? size : 1); }
BOOL HeapFree(HANDLE, DWORD, LPVOID p) { free(p); return TRUE; }
HANDLE LocalFree(HANDLE p) { free(p); return nullptr; }

NTSTATUS BCryptGenRandom(void*, UCHAR* buf, ULONG n, ULONG) {
    const int fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
    ULONG done = 0;
    while (fd >= 0 && done < n) {
        const ssize_t r = read(fd, buf + done, n - done);
        if (r > 0) done += static_cast<ULONG>(r);
        else if (r == 0 || errno != EINTR) break;
    }
    if (fd >= 0) close(fd);
    return done == n ? 0 : static_cast<NTSTATUS>(0xC0000001);               // STATUS_UNSUCCESSFUL
}
