// The few file operations log files need. <filesystem> would do, but makes
// every application noticeably slower to build and larger.
//
// Paths are UTF-8, and '/' separates their parts on every system.
#pragma once

#include <coil/runtime.hpp>

#include <cerrno>
#include <cstring>

#ifdef _WIN32
#include <direct.h>
#include <sys/stat.h>
#include <wchar.h>
#else
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace coil {
namespace boot {
namespace files {

struct Info {
    bool file = false, dir = false; // neither for links and devices
    std::time_t written = 0;
};

#ifdef _WIN32

inline std::wstring wide(const String &s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<std::size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), &w[0], n);
    return w;
}

inline String narrow(const wchar_t *w) {
    int len = static_cast<int>(wcslen(w));
    int n = WideCharToMultiByte(CP_UTF8, 0, w, len, nullptr, 0, nullptr, nullptr);
    String s(static_cast<std::size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w, len, &s[0], n, nullptr, nullptr);
    return s;
}

inline String working_dir() {
    wchar_t *w = _wgetcwd(nullptr, 0);
    String s = w ? narrow(w) : String(".");
    std::free(w);
    return s;
}

inline bool is_absolute(const String &p) {
    return !p.empty() && (p[0] == '/' || p[0] == '\\' || (p.size() > 1 && p[1] == ':'));
}

inline std::FILE *open_append(const String &path) { return _wfopen(wide(path).c_str(), L"ab"); }
inline int make_dir(const String &path) { return _wmkdir(wide(path).c_str()); }
inline bool remove_file(const String &path) { return DeleteFileW(wide(path).c_str()) != 0; }
inline bool remove_empty_dir(const String &path) { return RemoveDirectoryW(wide(path).c_str()) != 0; }

inline Info info(const String &path) {
    Info out;
    WIN32_FILE_ATTRIBUTE_DATA d;
    if (!GetFileAttributesExW(wide(path).c_str(), GetFileExInfoStandard, &d)) return out;
    if (d.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DEVICE)) return out;
    out.dir = (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    out.file = !out.dir;
    // 100 ns units since 1601.
    std::uint64_t t = (static_cast<std::uint64_t>(d.ftLastWriteTime.dwHighDateTime) << 32) | d.ftLastWriteTime.dwLowDateTime;
    out.written = static_cast<std::time_t>(static_cast<std::int64_t>(t / 10000000) - 11644473600LL);
    return out;
}

inline std::vector<String> list(const String &dir) {
    std::vector<String> out;
    WIN32_FIND_DATAW d;
    HANDLE h = FindFirstFileW(wide(dir + "/*").c_str(), &d);
    if (h == INVALID_HANDLE_VALUE) return out;
    do {
        out.push_back(narrow(d.cFileName));
    } while (FindNextFileW(h, &d));
    FindClose(h);
    return out;
}

#else

inline String working_dir() {
    std::vector<char> buf(256);
    while (!getcwd(buf.data(), buf.size())) {
        if (errno != ERANGE) return ".";
        buf.resize(buf.size() * 2);
    }
    return buf.data();
}

inline bool is_absolute(const String &p) { return !p.empty() && p[0] == '/'; }
inline std::FILE *open_append(const String &path) { return std::fopen(path.c_str(), "ab"); }
inline int make_dir(const String &path) { return mkdir(path.c_str(), 0777); }
inline bool remove_file(const String &path) { return unlink(path.c_str()) == 0; }
inline bool remove_empty_dir(const String &path) { return rmdir(path.c_str()) == 0; }

inline Info info(const String &path) {
    Info out;
    struct stat st;
    if (lstat(path.c_str(), &st) != 0) return out;
    out.file = S_ISREG(st.st_mode);
    out.dir = S_ISDIR(st.st_mode);
    out.written = st.st_mtime;
    return out;
}

inline std::vector<String> list(const String &dir) {
    std::vector<String> out;
    DIR *d = opendir(dir.c_str());
    if (!d) return out;
    while (dirent *e = readdir(d)) out.push_back(e->d_name);
    closedir(d);
    return out;
}

#endif

// `path` from `base`, with single '/' separators and no "." parts, so that
// the same file always has the same path.
inline String resolve(const String &base, const String &path) {
    String full = is_absolute(path) ? path : base + "/" + path;
    String out;
#ifdef _WIN32
    for (char &c : full) {
        if (c == '\\') c = '/';
    }
    if (full.compare(0, 2, "//") == 0) out = "/"; // a network path: //server/share
#endif
    for (std::size_t i = 0; i < full.size(); i++) {
        if (full[i] == '/') {
            while (i + 1 < full.size() && (full[i + 1] == '/' ||
                                           (full[i + 1] == '.' && i + 2 < full.size() && full[i + 2] == '/'))) {
                i += full[i + 1] == '/' ? 1 : 2;
            }
        }
        out += full[i];
    }
    return out;
}

// Creates the directories that lead to the file `path`. Returns 0, or the
// errno of the first that failed.
inline int make_parents(const String &path) {
    int error = 0;
    for (std::size_t i = path.find('/', 1); i != String::npos; i = path.find('/', i + 1)) {
        String dir = path.substr(0, i);
        if (make_dir(dir) == 0 || error) continue;
        int e = errno;
        // Existing ones (and a Windows drive) may fail in other ways than EEXIST.
        if (e != EEXIST && !info(dir).dir) error = e;
    }
    return error;
}

} // namespace files
} // namespace boot
} // namespace coil
