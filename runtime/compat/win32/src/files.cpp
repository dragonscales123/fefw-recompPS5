// SPDX-License-Identifier: GPL-3.0-or-later
// Files, directories and paths over POSIX. Paths are UTF-8 with either slash; names keep their case (no case folding here).
#include "nxwin.h"

#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <climits>

namespace nxwin {
namespace {

struct File : Object {
    int fd = -1;
    bool keep = false;                      // a standard stream: not ours to close
    bool overlapped = false;
    std::string delete_path;                // FILE_FLAG_DELETE_ON_CLOSE
    File() : Object(Kind::File) {}
    ~File() override {
        if (fd >= 0 && !keep) close(fd);
        if (!delete_path.empty()) unlink(delete_path.c_str());
    }
};

struct Find : Object {
    DIR* dir = nullptr;
    std::string path;                       // of the directory, with its slash
    std::wstring mask;
    Find() : Object(Kind::Find) {}
    ~Find() override { if (dir) closedir(dir); }
};

FILETIME to_filetime(const timespec& t) {
    const uint64_t v = static_cast<uint64_t>(t.tv_sec) * 10000000 + static_cast<uint64_t>(t.tv_nsec) / 100 + 116444736000000000ull;
    return {static_cast<DWORD>(v), static_cast<DWORD>(v >> 32)};
}
DWORD attributes_of(const struct stat& st, const char* name) {
    DWORD a = 0;
    if (S_ISDIR(st.st_mode)) a |= FILE_ATTRIBUTE_DIRECTORY;
    if (!(st.st_mode & 0222)) a |= FILE_ATTRIBUTE_READONLY;
    const char* base = name ? strrchr(name, '/') : nullptr;
    base = base ? base + 1 : name;
    if (base && base[0] == '.' && base[1] && strcmp(base, "..") != 0) a |= FILE_ATTRIBUTE_HIDDEN;
    return a ? a : FILE_ATTRIBUTE_NORMAL;
}
template <class T> void fill(T* d, const struct stat& st, const char* name) {
    d->dwFileAttributes = attributes_of(st, name);
    d->ftCreationTime = to_filetime(st.st_ctim);
    d->ftLastAccessTime = to_filetime(st.st_atim);
    d->ftLastWriteTime = to_filetime(st.st_mtim);
    const uint64_t size = S_ISDIR(st.st_mode) ? 0 : static_cast<uint64_t>(st.st_size);
    d->nFileSizeHigh = static_cast<DWORD>(size >> 32);
    d->nFileSizeLow = static_cast<DWORD>(size);
}
BOOL failed(int e = errno) {
    SetLastError(error_from_errno(e));
    return FALSE;
}
File* file_of(HANDLE h) { return static_cast<File*>(object_of(h, Kind::File)); }

// '*' and '?' as the Windows find functions take them ("*.*" is every name).
bool matches(const wchar_t* m, const wchar_t* n) {
    for (; *m; ++m, ++n) {
        if (*m == L'*') {
            while (*m == L'*') ++m;
            if (!*m) return true;
            for (; *n; ++n)
                if (matches(m, n)) return true;
            return false;
        }
        if (!*n || (*m != L'?' && towlower(static_cast<wint_t>(*m)) != towlower(static_cast<wint_t>(*n)))) return false;
    }
    return !*n;
}
bool next_entry(Find* f, WIN32_FIND_DATAW* data) {
    while (const dirent* e = readdir(f->dir)) {
        const std::wstring name = widen(e->d_name);
        if (name.size() >= MAX_PATH || !matches(f->mask.c_str(), name.c_str())) continue;
        const std::string full = f->path + e->d_name;
        struct stat st;
        if (stat(full.c_str(), &st) != 0 && lstat(full.c_str(), &st) != 0) continue;
        *data = {};
        fill(data, st, e->d_name);
        wmemcpy(data->cFileName, name.c_str(), name.size() + 1);
        return true;
    }
    return false;
}

HANDLE open_file(const std::string& path, DWORD access, DWORD disposition, DWORD flags) {
    const auto fail = [](DWORD e) { SetLastError(e); return INVALID_HANDLE_VALUE; };
    if (path.empty()) return fail(ERROR_PATH_NOT_FOUND);
    const bool write = (access & (GENERIC_WRITE | FILE_APPEND_DATA)) != 0, read = (access & GENERIC_READ) != 0;
    int o = write ? (read ? O_RDWR : O_WRONLY) : O_RDONLY;
    if ((access & FILE_APPEND_DATA) && !(access & GENERIC_WRITE)) o |= O_APPEND;
    struct stat st;
    const bool existed = stat(path.c_str(), &st) == 0;
    if (existed && S_ISDIR(st.st_mode) && (write || !(flags & FILE_FLAG_BACKUP_SEMANTICS))) return fail(ERROR_ACCESS_DENIED);
    switch (disposition) {
        case CREATE_NEW: o |= O_CREAT | O_EXCL; break;
        case CREATE_ALWAYS: o |= O_CREAT | O_TRUNC; break;
        case OPEN_ALWAYS: o |= O_CREAT; break;
        case OPEN_EXISTING: break;
        case TRUNCATE_EXISTING: o |= O_TRUNC; break;
        default: return fail(ERROR_INVALID_PARAMETER);
    }
    int fd;
    do fd = open(path.c_str(), o | O_CLOEXEC, 0666);
    while (fd < 0 && errno == EINTR);
    if (fd < 0) return fail(error_from_errno(errno));
    auto* f = new File;
    f->fd = fd;
    f->overlapped = (flags & FILE_FLAG_OVERLAPPED) != 0;
    if (flags & FILE_FLAG_DELETE_ON_CLOSE) f->delete_path = path;
    SetLastError(existed && (disposition == CREATE_ALWAYS || disposition == OPEN_ALWAYS) ? ERROR_ALREADY_EXISTS : ERROR_SUCCESS);
    return static_cast<Object*>(f);
}

DWORD attributes(const std::string& path) {
    struct stat st;
    if (stat(path.c_str(), &st) != 0) { failed(); return INVALID_FILE_ATTRIBUTES; }
    return attributes_of(st, path.c_str());
}
BOOL attributes_ex(const std::string& path, void* data) {
    struct stat st;
    if (stat(path.c_str(), &st) != 0) return failed();
    fill(static_cast<WIN32_FILE_ATTRIBUTE_DATA*>(data), st, path.c_str());
    return TRUE;
}
BOOL delete_file(const std::string& path) {
    struct stat st;
    if (lstat(path.c_str(), &st) != 0) return failed();
    if (S_ISDIR(st.st_mode)) return failed(EACCES);
    return unlink(path.c_str()) == 0 ? TRUE : failed();
}
BOOL copy_file(const std::string& from, const std::string& to, bool must_be_new) {
    const int in = open(from.c_str(), O_RDONLY | O_CLOEXEC);
    if (in < 0) return failed();
    const int out = open(to.c_str(), O_WRONLY | O_CREAT | O_CLOEXEC | (must_be_new ? O_EXCL : O_TRUNC), 0666);
    int e = out < 0 ? errno : 0;
    std::vector<char> buf(size_t{256} << 10);
    while (!e) {
        const ssize_t n = read(in, buf.data(), buf.size());
        if (n == 0) break;
        if (n < 0) { if (errno != EINTR) e = errno; continue; }
        for (ssize_t done = 0; done < n && !e;) {
            const ssize_t w = write(out, buf.data() + done, static_cast<size_t>(n - done));
            if (w > 0) done += w;
            else if (errno != EINTR) e = errno;
        }
    }
    close(in);
    if (out >= 0 && close(out) != 0 && !e) e = errno;
    return e ? failed(e) : TRUE;
}
BOOL move_file(const std::string& from, const std::string& to, DWORD flags) {
    struct stat st;
    if (lstat(from.c_str(), &st) != 0) return failed();
    if (!(flags & MOVEFILE_REPLACE_EXISTING) && from != to && lstat(to.c_str(), &st) == 0) { SetLastError(ERROR_ALREADY_EXISTS); return FALSE; }
    if (rename(from.c_str(), to.c_str()) == 0) return TRUE;
    if (errno != EXDEV || !(flags & MOVEFILE_COPY_ALLOWED)) return failed();
    if (!copy_file(from, to, false)) return FALSE;
    unlink(from.c_str());
    return TRUE;
}
BOOL make_dir(const std::string& path) {
    if (mkdir(path.c_str(), 0777) == 0) return TRUE;
    if (errno == EEXIST) { SetLastError(ERROR_ALREADY_EXISTS); return FALSE; }
    return failed(errno == ENOENT ? ENOTDIR : errno);           // a missing parent: ERROR_PATH_NOT_FOUND
}
BOOL remove_dir(const std::string& path) { return rmdir(path.c_str()) == 0 ? TRUE : failed(); }

std::string current_dir() {
    char buf[PATH_MAX];
    return getcwd(buf, sizeof buf) ? buf : "/";
}
std::string temp_dir() {
    const char* t = getenv("TMPDIR");
    std::string s = t && *t ? t : "/tmp";
    if (s.back() != '/') s += '/';
    return s;
}
// How the path functions return text: the length without the end, or the size needed with it.
template <class C> DWORD give(const std::basic_string<C>& s, C* buf, DWORD n) {
    if (s.size() + 1 > n) return static_cast<DWORD>(s.size() + 1);
    std::copy(s.c_str(), s.c_str() + s.size() + 1, buf);
    return static_cast<DWORD>(s.size());
}
void complete(OVERLAPPED* ov, size_t n) {
    ov->Internal = 0;
    ov->InternalHigh = n;
    if (ov->hEvent) SetEvent(ov->hEvent);
}

}  // namespace
}  // namespace nxwin

using namespace nxwin;

HANDLE CreateFileA(LPCSTR p, DWORD a, DWORD, LPSECURITY_ATTRIBUTES, DWORD d, DWORD f, HANDLE) { return open_file(host_path(p), a, d, f); }
HANDLE CreateFileW(LPCWSTR p, DWORD a, DWORD, LPSECURITY_ATTRIBUTES, DWORD d, DWORD f, HANDLE) {
    return open_file(host_path(narrow(p).c_str()), a, d, f);
}
HANDLE CreateFileW(LPCSTR p, DWORD a, DWORD s, LPSECURITY_ATTRIBUTES sa, DWORD d, DWORD f, HANDLE t) { return CreateFileA(p, a, s, sa, d, f, t); }

// Every transfer is done when the call returns, for an overlapped handle too.
BOOL ReadFile(HANDLE h, LPVOID buf, DWORD n, LPDWORD got, OVERLAPPED* ov) {
    if (got) *got = 0;
    File* f = file_of(h);
    if (!f) return FALSE;
    size_t done = 0;
    off_t at = ov ? static_cast<off_t>(uint64_t{ov->OffsetHigh} << 32 | ov->Offset) : 0;
    while (done < n) {
        char* to = static_cast<char*>(buf) + done;
        const ssize_t r = ov ? pread(f->fd, to, n - done, at + static_cast<off_t>(done)) : read(f->fd, to, n - done);
        if (r < 0) {
            if (errno == EINTR) continue;
            if (done) break;
            return failed();
        }
        if (r == 0) break;
        done += static_cast<size_t>(r);
    }
    if (got) *got = static_cast<DWORD>(done);
    if (ov) {
        if (n && !done) { SetLastError(ERROR_HANDLE_EOF); return FALSE; }
        if (!f->overlapped) lseek(f->fd, at + static_cast<off_t>(done), SEEK_SET);      // a synchronous handle's position follows
        complete(ov, done);
    }
    return TRUE;
}
BOOL WriteFile(HANDLE h, LPCVOID buf, DWORD n, LPDWORD put, OVERLAPPED* ov) {
    if (put) *put = 0;
    File* f = file_of(h);
    if (!f) return FALSE;
    size_t done = 0;
    off_t at = ov ? static_cast<off_t>(uint64_t{ov->OffsetHigh} << 32 | ov->Offset) : 0;
    while (done < n) {
        const char* from = static_cast<const char*>(buf) + done;
        const ssize_t r = ov ? pwrite(f->fd, from, n - done, at + static_cast<off_t>(done)) : write(f->fd, from, n - done);
        if (r < 0) {
            if (errno == EINTR) continue;
            if (put) *put = static_cast<DWORD>(done);
            return failed();
        }
        done += static_cast<size_t>(r);
    }
    if (put) *put = static_cast<DWORD>(done);
    if (ov) {
        if (!f->overlapped) lseek(f->fd, at + static_cast<off_t>(done), SEEK_SET);
        complete(ov, done);
    }
    return TRUE;
}
BOOL FlushFileBuffers(HANDLE h) {
    File* f = file_of(h);
    if (!f) return FALSE;
    return fsync(f->fd) == 0 || errno == EINVAL ? TRUE : failed();
}
BOOL GetFileSizeEx(HANDLE h, LARGE_INTEGER* size) {
    File* f = file_of(h);
    struct stat st;
    if (!f) return FALSE;
    if (fstat(f->fd, &st) != 0) return failed();
    size->QuadPart = st.st_size;
    return TRUE;
}
BOOL SetFilePointerEx(HANDLE h, LARGE_INTEGER to, LARGE_INTEGER* now, DWORD method) {
    File* f = file_of(h);
    if (!f) return FALSE;
    const off_t p = lseek(f->fd, to.QuadPart, method == FILE_BEGIN ? SEEK_SET : method == FILE_CURRENT ? SEEK_CUR : SEEK_END);
    if (p < 0) return failed();
    if (now) now->QuadPart = p;
    return TRUE;
}
DWORD SetFilePointer(HANDLE h, LONG to, LONG* to_high, DWORD method) {
    LARGE_INTEGER d, now;
    d.QuadPart = to_high ? static_cast<LONGLONG>(static_cast<uint64_t>(static_cast<uint32_t>(*to_high)) << 32 | static_cast<uint32_t>(to)) : to;
    if (!SetFilePointerEx(h, d, &now, method)) return INVALID_FILE_SIZE;
    if (to_high) *to_high = now.HighPart;
    SetLastError(ERROR_SUCCESS);
    return now.LowPart;
}
BOOL SetEndOfFile(HANDLE h) {
    File* f = file_of(h);
    if (!f) return FALSE;
    const off_t p = lseek(f->fd, 0, SEEK_CUR);
    return p >= 0 && ftruncate(f->fd, p) == 0 ? TRUE : failed();
}
BOOL GetFileInformationByHandle(HANDLE h, BY_HANDLE_FILE_INFORMATION* info) {
    File* f = file_of(h);
    struct stat st;
    if (!f) return FALSE;
    if (fstat(f->fd, &st) != 0) return failed();
    fill(info, st, nullptr);
    info->dwVolumeSerialNumber = static_cast<DWORD>(st.st_dev);
    info->nNumberOfLinks = static_cast<DWORD>(st.st_nlink);
    info->nFileIndexHigh = static_cast<DWORD>(static_cast<uint64_t>(st.st_ino) >> 32);
    info->nFileIndexLow = static_cast<DWORD>(st.st_ino);
    return TRUE;
}

DWORD GetFileAttributesA(LPCSTR p) { return attributes(host_path(p)); }
DWORD GetFileAttributesW(LPCWSTR p) { return attributes(host_path(narrow(p).c_str())); }
DWORD GetFileAttributesW(LPCSTR p) { return attributes(host_path(p)); }
BOOL GetFileAttributesExA(LPCSTR p, GET_FILEEX_INFO_LEVELS, LPVOID d) { return attributes_ex(host_path(p), d); }
BOOL GetFileAttributesExW(LPCWSTR p, GET_FILEEX_INFO_LEVELS, LPVOID d) { return attributes_ex(host_path(narrow(p).c_str()), d); }
BOOL GetFileAttributesExW(LPCSTR p, GET_FILEEX_INFO_LEVELS, LPVOID d) { return attributes_ex(host_path(p), d); }
BOOL DeleteFileA(LPCSTR p) { return delete_file(host_path(p)); }
BOOL DeleteFileW(LPCWSTR p) { return delete_file(host_path(narrow(p).c_str())); }
BOOL DeleteFileW(LPCSTR p) { return delete_file(host_path(p)); }
BOOL CopyFileA(LPCSTR a, LPCSTR b, BOOL must_be_new) { return copy_file(host_path(a), host_path(b), must_be_new); }
BOOL MoveFileExA(LPCSTR a, LPCSTR b, DWORD f) { return move_file(host_path(a), host_path(b), f); }
BOOL MoveFileExW(LPCWSTR a, LPCWSTR b, DWORD f) { return move_file(host_path(narrow(a).c_str()), host_path(narrow(b).c_str()), f); }
BOOL MoveFileExW(LPCSTR a, LPCSTR b, DWORD f) { return MoveFileExA(a, b, f); }
BOOL CreateDirectoryA(LPCSTR p, LPSECURITY_ATTRIBUTES) { return make_dir(host_path(p)); }
BOOL CreateDirectoryW(LPCWSTR p, LPSECURITY_ATTRIBUTES) { return make_dir(host_path(narrow(p).c_str())); }
BOOL RemoveDirectoryA(LPCSTR p) { return remove_dir(host_path(p)); }
BOOL RemoveDirectoryW(LPCWSTR p) { return remove_dir(host_path(narrow(p).c_str())); }

HANDLE FindFirstFileW(LPCWSTR pattern, WIN32_FIND_DATAW* data) {
    const std::string p = host_path(narrow(pattern).c_str());
    const size_t slash = p.rfind('/');
    auto* f = new Find;
    f->path = slash == std::string::npos ? "./" : p.substr(0, slash + 1);
    f->mask = widen((slash == std::string::npos ? p : p.substr(slash + 1)).c_str());
    if (f->mask == L"*.*") f->mask = L"*";
    f->dir = opendir(f->path.c_str());
    if (!f->dir) SetLastError(ERROR_PATH_NOT_FOUND);
    else if (next_entry(f, data)) return static_cast<Object*>(f);
    else SetLastError(ERROR_FILE_NOT_FOUND);
    release(f);
    return INVALID_HANDLE_VALUE;
}
HANDLE FindFirstFileExW(LPCWSTR pattern, FINDEX_INFO_LEVELS, LPVOID data, FINDEX_SEARCH_OPS, LPVOID, DWORD) {
    return FindFirstFileW(pattern, static_cast<WIN32_FIND_DATAW*>(data));
}
BOOL FindNextFileW(HANDLE h, WIN32_FIND_DATAW* data) {
    auto* f = static_cast<Find*>(object_of(h, Kind::Find));
    if (!f) return FALSE;
    if (next_entry(f, data)) return TRUE;
    SetLastError(ERROR_NO_MORE_FILES);
    return FALSE;
}
BOOL FindClose(HANDLE h) { return CloseHandle(h); }

DWORD GetFullPathNameA(LPCSTR path, DWORD n, LPSTR buf, LPSTR* file) {
    std::string p = host_path(path);
    if (p.empty() || p[0] != '/') p = current_dir() + "/" + p;
    std::vector<std::string> parts;
    for (size_t i = 0; i < p.size();) {
        size_t e = p.find('/', i);
        if (e == std::string::npos) e = p.size();
        const std::string part = p.substr(i, e - i);
        if (part == "..") { if (!parts.empty()) parts.pop_back(); }
        else if (!part.empty() && part != ".") parts.push_back(part);
        i = e + 1;
    }
    std::string out;
    for (const auto& part : parts) out += "/" + part;
    if (out.empty()) out = "/";
    const DWORD r = give(out, buf, n);
    if (file) *file = r < n ? buf + out.rfind('/') + 1 : nullptr;
    return r;
}
DWORD GetCurrentDirectoryA(DWORD n, LPSTR buf) { return give(current_dir(), buf, n); }
DWORD GetCurrentDirectoryW(DWORD n, LPWSTR buf) { return give(widen(current_dir().c_str()), buf, n); }
DWORD GetTempPathA(DWORD n, LPSTR buf) { return give(temp_dir(), buf, n); }
DWORD GetTempPathW(DWORD n, LPWSTR buf) { return give(widen(temp_dir().c_str()), buf, n); }

UINT GetTempFileNameA(LPCSTR dir, LPCSTR prefix, UINT, LPSTR buf) {
    snprintf(buf, MAX_PATH, "%s/%.3sXXXXXX", host_path(dir).c_str(), prefix);
    const int fd = mkstemp(buf);
    if (fd < 0) { failed(); return 0; }
    close(fd);
    return 1;
}

HANDLE GetStdHandle(DWORD which) {
    const int fd = which == STD_INPUT_HANDLE ? 0 : which == STD_OUTPUT_HANDLE ? 1 : which == STD_ERROR_HANDLE ? 2 : -1;
    if (fd < 0) { SetLastError(ERROR_INVALID_HANDLE); return INVALID_HANDLE_VALUE; }
    static File* const files = [] {
        auto* f = new File[3];
        for (int i = 0; i < 3; ++i) { f[i].fd = i; f[i].keep = true; f[i].refs = 1 << 30; }     // never closed for good
        return f;
    }();
    return static_cast<Object*>(&files[fd]);
}

FILE* _wfopen(const char* path, const wchar_t* mode) {
    std::string m;
    for (; *mode && *mode != L','; ++mode)                  // L",ccs=UTF-8" and the like: text is UTF-8 here
        if (*mode != L't' && *mode != L'N' && *mode != L'S' && *mode != L' ') m += static_cast<char>(*mode);
    return fopen(host_path(path).c_str(), m.c_str());
}
FILE* _wfopen(const wchar_t* path, const wchar_t* mode) { return _wfopen(narrow(path).c_str(), mode); }
FILE* _fsopen(const char* path, const char* mode, int) { return fopen(host_path(path).c_str(), mode); }
