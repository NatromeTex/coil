// coil.io: InputStream, OutputStream, BufferedReader, Path, Files and
// Resources. Included by <coil/runtime.hpp>.
//
// Streams and readers are handles: copies are the same stream. What they read
// from and write to is a Source or a Sink, which files implement here and the
// web server for response bodies. Handles lock themselves, as components that
// hold one do not lock for calls on it.
//
// Paths are UTF-8, and '/' separates their parts on every system.
#pragma once

#include <coil/runtime.hpp>
#include <coil/net/socket.hpp> // <windows.h>, in the order it needs
#include <coil/boot/files.hpp>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <memory>
#include <mutex>
#include <vector>

#ifndef _WIN32
#include <fcntl.h>
#endif

namespace coil {
namespace io {

// What an InputStream reads from. Failures are thrown as IOException.
class Source {
public:
    virtual ~Source() = default;
    // Up to n bytes, waiting for at least one; 0 at the end.
    virtual std::size_t read(char *buf, std::size_t n) = 0;
    virtual void close() {}
};

// What an OutputStream writes to.
class Sink {
public:
    virtual ~Sink() = default;
    virtual void write(const char *buf, std::size_t n) = 0;
    virtual void flush() {}
    virtual void close() {}
};

[[noreturn]] inline void fail(const char *type, const String &message) { throw Panic(String(type) + ": " + message); }

// ---- The platform -------------------------------------------------------------

namespace detail {

constexpr std::size_t chunk = 64 * 1024;

enum class Problem { None, Missing, Exists, NotEmpty, Denied, NotDir, CrossDevice, Other };

#ifdef _WIN32

inline Problem problem(DWORD e) {
    switch (e) {
    case ERROR_FILE_NOT_FOUND:
    case ERROR_PATH_NOT_FOUND:
    case ERROR_INVALID_NAME: return Problem::Missing;
    case ERROR_FILE_EXISTS:
    case ERROR_ALREADY_EXISTS: return Problem::Exists;
    case ERROR_DIR_NOT_EMPTY: return Problem::NotEmpty;
    case ERROR_ACCESS_DENIED:
    case ERROR_SHARING_VIOLATION: return Problem::Denied;
    case ERROR_DIRECTORY: return Problem::NotDir;
    default: return Problem::Other;
    }
}
inline int last_error() { return static_cast<int>(GetLastError()); }
inline String error_text(int e) { return net::error_string(e); }
inline Problem problem_of(int e) { return problem(static_cast<DWORD>(e)); }

#else

inline int last_error() { return errno; }
inline String error_text(int e) { return std::strerror(e); }
inline Problem problem_of(int e) {
    switch (e) {
    case ENOENT: return Problem::Missing;
    case EEXIST: return Problem::Exists;
    case ENOTEMPTY: return Problem::NotEmpty;
    case EACCES:
    case EPERM: return Problem::Denied;
    case ENOTDIR: return Problem::NotDir;
    case EXDEV: return Problem::CrossDevice;
    default: return Problem::Other;
    }
}

#endif

// java.nio.file's exceptions, with its messages.
[[noreturn]] inline void file_error(const String &path, int error = last_error()) {
    switch (problem_of(error)) {
    case Problem::Missing: fail("NoSuchFileException", path);
    case Problem::Exists: fail("FileAlreadyExistsException", path);
    case Problem::NotEmpty: fail("DirectoryNotEmptyException", path);
    default: fail("FileSystemException", path + ": " + error_text(error));
    }
}

// An open file.
class File {
public:
    enum Mode { Read, Replace, CreateNew };

    File(const String &path, Mode mode, [[maybe_unused]] unsigned permissions = 0666) : path_(path) {
#ifdef _WIN32
        h_ = CreateFileW(boot::files::wide(path).c_str(), mode == Read ? GENERIC_READ : GENERIC_WRITE,
                         FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                         mode == Read ? OPEN_EXISTING : mode == Replace ? CREATE_ALWAYS : CREATE_NEW,
                         FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h_ == INVALID_HANDLE_VALUE) file_error(path);
#else
        int flags = mode == Read ? O_RDONLY : O_WRONLY | O_CREAT | (mode == Replace ? O_TRUNC : O_EXCL);
        fd_ = ::open(path.c_str(), flags | O_CLOEXEC, permissions);
        if (fd_ < 0) file_error(path);
#endif
    }
    File(const File &) = delete;
    File &operator=(const File &) = delete;
    ~File() { close(); }

    void close() {
#ifdef _WIN32
        if (h_ != INVALID_HANDLE_VALUE) CloseHandle(h_);
        h_ = INVALID_HANDLE_VALUE;
#else
        if (fd_ >= 0) ::close(fd_);
        fd_ = -1;
#endif
    }

    std::size_t read(char *buf, std::size_t n) {
#ifdef _WIN32
        DWORD got = 0;
        if (!ReadFile(h_, buf, static_cast<DWORD>(std::min<std::size_t>(n, 1 << 30)), &got, nullptr)) broken();
        return got;
#else
        for (;;) {
            auto got = ::read(fd_, buf, n);
            if (got >= 0) return static_cast<std::size_t>(got);
            if (errno != EINTR) broken();
        }
#endif
    }

    void write(const char *buf, std::size_t n) {
        while (n > 0) {
#ifdef _WIN32
            DWORD put = 0;
            if (!WriteFile(h_, buf, static_cast<DWORD>(std::min<std::size_t>(n, 1 << 30)), &put, nullptr)) broken();
#else
            auto put = ::write(fd_, buf, n);
            if (put < 0) {
                if (errno == EINTR) continue;
                broken();
            }
#endif
            buf += put;
            n -= static_cast<std::size_t>(put);
        }
    }

    void seek(std::uint64_t at) {
#ifdef _WIN32
        LARGE_INTEGER to;
        to.QuadPart = static_cast<LONGLONG>(at);
        if (!SetFilePointerEx(h_, to, nullptr, FILE_BEGIN)) broken();
#else
        if (::lseek(fd_, static_cast<off_t>(at), SEEK_SET) < 0) broken();
#endif
    }

    // The size of a regular file; fails for anything else.
    std::uint64_t size() {
#ifdef _WIN32
        LARGE_INTEGER n;
        if (GetFileType(h_) != FILE_TYPE_DISK || !GetFileSizeEx(h_, &n)) broken();
        return static_cast<std::uint64_t>(n.QuadPart);
#else
        struct stat st;
        if (::fstat(fd_, &st) != 0) broken();
        if (!S_ISREG(st.st_mode)) fail("IOException", path_ + ": not a regular file");
        return static_cast<std::uint64_t>(st.st_size);
#endif
    }

private:
    [[noreturn]] void broken() const { fail("IOException", path_ + ": " + error_text(last_error())); }

    String path_;
#ifdef _WIN32
    HANDLE h_ = INVALID_HANDLE_VALUE;
#else
    int fd_ = -1;
#endif
};

struct Info {
    bool exists = false, file = false, dir = false, link = false;
    std::uint64_t size = 0, device = 0, inode = 0;
    Int seconds = 0, nanos = 0; // last modified
    unsigned permissions = 0666;
    int error = 0; // why it does not exist
};

// `follow`: what a symbolic link names, rather than the link.
inline Info info(const String &path, bool follow = true) {
    Info out;
#ifdef _WIN32
    std::wstring w = boot::files::wide(path);
    DWORD attributes = GetFileAttributesW(w.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES) {
        out.error = last_error();
        return out;
    }
    out.link = (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
    HANDLE h = CreateFileW(w.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                           FILE_FLAG_BACKUP_SEMANTICS | (follow ? 0 : FILE_FLAG_OPEN_REPARSE_POINT), nullptr);
    BY_HANDLE_FILE_INFORMATION d;
    if (h == INVALID_HANDLE_VALUE || !GetFileInformationByHandle(h, &d)) {
        out.error = last_error();
        if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
        return out;
    }
    CloseHandle(h);
    out.exists = true;
    out.dir = (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    out.file = !out.dir;
    out.size = (static_cast<std::uint64_t>(d.nFileSizeHigh) << 32) | d.nFileSizeLow;
    out.device = d.dwVolumeSerialNumber;
    out.inode = (static_cast<std::uint64_t>(d.nFileIndexHigh) << 32) | d.nFileIndexLow;
    // 100 ns units since 1601.
    std::uint64_t t = (static_cast<std::uint64_t>(d.ftLastWriteTime.dwHighDateTime) << 32) | d.ftLastWriteTime.dwLowDateTime;
    out.seconds = static_cast<Int>(t / 10000000) - 11644473600LL;
    out.nanos = static_cast<Int>(t % 10000000) * 100;
#else
    struct stat st;
    if ((follow ? ::stat(path.c_str(), &st) : ::lstat(path.c_str(), &st)) != 0) {
        out.error = errno;
        return out;
    }
    out.exists = true;
    out.file = S_ISREG(st.st_mode);
    out.dir = S_ISDIR(st.st_mode);
    out.link = S_ISLNK(st.st_mode);
    out.size = static_cast<std::uint64_t>(st.st_size);
    out.device = static_cast<std::uint64_t>(st.st_dev);
    out.inode = static_cast<std::uint64_t>(st.st_ino);
    out.seconds = static_cast<Int>(st.st_mtime);
#ifdef __APPLE__
    out.nanos = st.st_mtimespec.tv_nsec;
#else
    out.nanos = st.st_mtim.tv_nsec;
#endif
    out.permissions = st.st_mode & 0777;
#endif
    return out;
}

inline Info existing(const String &path, bool follow = true) {
    Info i = info(path, follow);
    if (!i.exists) file_error(path, i.error);
    return i;
}

// The names in a directory, without "." and "..".
inline std::vector<String> names(const String &dir) {
    std::vector<String> out;
    auto add = [&](const String &n) {
        if (n != "." && n != "..") out.push_back(n);
    };
#ifdef _WIN32
    WIN32_FIND_DATAW d;
    HANDLE h = FindFirstFileW(boot::files::wide(dir + "/*").c_str(), &d);
    if (h == INVALID_HANDLE_VALUE) file_error(dir);
    do {
        add(boot::files::narrow(d.cFileName));
    } while (FindNextFileW(h, &d));
    FindClose(h);
#else
    DIR *d = ::opendir(dir.c_str());
    if (!d) file_error(dir);
    while (dirent *e = ::readdir(d)) add(e->d_name);
    ::closedir(d);
#endif
    return out;
}

inline void make_dir(const String &path) {
    if (boot::files::make_dir(path) == 0) return;
#ifdef _WIN32
    file_error(path, errno == EEXIST ? ERROR_ALREADY_EXISTS : errno == ENOENT ? ERROR_PATH_NOT_FOUND : ERROR_ACCESS_DENIED);
#else
    file_error(path);
#endif
}

inline void remove(const String &path, const Info &i) {
#ifdef _WIN32
    DWORD attributes = GetFileAttributesW(boot::files::wide(path).c_str());
    bool dir = attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY);
    (void)i;
#else
    bool dir = i.dir;
#endif
    if (dir ? boot::files::remove_empty_dir(path) : boot::files::remove_file(path)) return;
#ifndef _WIN32
    if (dir && errno == EEXIST) fail("DirectoryNotEmptyException", path);
#endif
    file_error(path);
}

struct FileSource final : Source {
    File file;
    explicit FileSource(const String &path) : file(path, File::Read) {}
    std::size_t read(char *buf, std::size_t n) override { return file.read(buf, n); }
    void close() override { file.close(); }
};

struct FileSink final : Sink {
    File file;
    explicit FileSink(const String &path, File::Mode mode = File::Replace, unsigned permissions = 0666)
        : file(path, mode, permissions) {}
    void write(const char *buf, std::size_t n) override { file.write(buf, n); }
    void close() override { file.close(); }
};

} // namespace detail

// ---- Streams --------------------------------------------------------------------

// What the copies of a stream or reader share.
struct HandleState {
    Object object; // one identity for all of them
    std::recursive_mutex m;
    bool closed = false;
};

// java.io.Closeable, as a handle.
class Handle : public lang::AutoCloseable {
public:
    const Object &coil_obj() const override { return state_->object; }
    String coil_str() override { return String(coil_class_name()) + "@" + rt::hex(coil_hash()); }
    Int coil_hash() override {
        return static_cast<Int>(static_cast<std::uint32_t>(state_->object.identity() * 0x9E3779B9u));
    }
    bool coil_equals(const ObjView &o) override { return o.object() == static_cast<const void *>(&state_->object); }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }

protected:
    Handle() = default;
    explicit Handle(std::shared_ptr<HandleState> s) : state_(std::move(s)) {}

    // Locks the stream, which must be open.
    std::unique_lock<std::recursive_mutex> open() const {
        std::unique_lock<std::recursive_mutex> lk(state_->m);
        if (state_->closed) fail("IOException", "Stream closed");
        return lk;
    }

    std::shared_ptr<HandleState> state_;
};

class OutputStream : public Handle {
public:
    static constexpr bool coil_handle = true;
    static constexpr const char *coil_qualified = "coil.io.OutputStream";
    OutputStream() = default;
    explicit OutputStream(std::shared_ptr<Sink> sink) : Handle(std::make_shared<State>(std::move(sink))) {}

    void write(const Nullable<Int> &b) {
        char c = static_cast<char>(rt::need(b, "write() argument is null") & 0xff);
        coil_write(&c, 1);
    }
    void write(const Nullable<String> &s) {
        const String &text = rt::need(s, "write() argument is null");
        coil_write(text.data(), text.size());
    }
    void coil_write(const char *buf, std::size_t n) {
        auto lk = open();
        sink().write(buf, n);
    }
    void flush() {
        auto lk = open();
        sink().flush();
    }
    void close() override {
        std::lock_guard<std::recursive_mutex> lk(state_->m);
        if (state_->closed) return;
        state_->closed = true;
        sink().close();
    }

    OutputStream *coil_clone() const override { return new OutputStream(*this); }
    const char *coil_class_name() const override { return coil_qualified; }
    bool coil_eq(const OutputStream &o) const { return state_ == o.state_; }
    Nullable<Boolean> equals(const Nullable<OutputStream> &o) { return !o.is_null() && coil_eq(o.unchecked()); }

private:
    struct State : HandleState {
        std::shared_ptr<Sink> sink;
        explicit State(std::shared_ptr<Sink> s) : sink(std::move(s)) {}
    };
    Sink &sink() const { return *static_cast<State &>(*state_).sink; }
};

class InputStream : public Handle {
public:
    static constexpr bool coil_handle = true;
    static constexpr const char *coil_qualified = "coil.io.InputStream";
    InputStream() = default;
    explicit InputStream(std::shared_ptr<Source> source) : Handle(std::make_shared<State>(std::move(source))) {}

    Nullable<Int> read() {
        char c;
        return coil_read(&c, 1) ? static_cast<Int>(static_cast<unsigned char>(c)) : Int(-1);
    }
    std::size_t coil_read(char *buf, std::size_t n) {
        auto lk = open();
        return source().read(buf, n);
    }
    Nullable<Int> transferTo(const Nullable<OutputStream> &to) {
        OutputStream out = rt::need(to, "transferTo() argument is null");
        std::vector<char> buf(detail::chunk);
        Int total = 0;
        while (std::size_t n = coil_read(buf.data(), buf.size())) {
            out.coil_write(buf.data(), n);
            total += static_cast<Int>(n);
        }
        return total;
    }
    void close() override {
        std::lock_guard<std::recursive_mutex> lk(state_->m);
        if (state_->closed) return;
        state_->closed = true;
        source().close();
    }
    const std::shared_ptr<Source> &coil_source() const { return static_cast<State &>(*state_).source; }

    InputStream *coil_clone() const override { return new InputStream(*this); }
    const char *coil_class_name() const override { return coil_qualified; }
    bool coil_eq(const InputStream &o) const { return state_ == o.state_; }
    Nullable<Boolean> equals(const Nullable<InputStream> &o) { return !o.is_null() && coil_eq(o.unchecked()); }

private:
    struct State : HandleState {
        std::shared_ptr<Source> source;
        explicit State(std::shared_ptr<Source> s) : source(std::move(s)) {}
    };
    Source &source() const { return *static_cast<State &>(*state_).source; }
};

class BufferedReader : public Handle {
public:
    static constexpr bool coil_handle = true;
    static constexpr const char *coil_qualified = "coil.io.BufferedReader";
    BufferedReader() = default;
    explicit BufferedReader(const Nullable<InputStream> &in)
        : Handle(std::make_shared<State>(rt::need(in, "BufferedReader() argument is null"))) {}

    // The next line, without its "\n", "\r" or "\r\n"; null at the end.
    Nullable<String> readLine() {
        auto lk = open();
        State &s = state();
        String line;
        bool any = false;
        for (;;) {
            if (s.at == s.end && !fill(s)) return any ? Nullable<String>(line) : Nullable<String>();
            if (s.skip_lf) {
                s.skip_lf = false;
                if (s.buf[s.at] == '\n') {
                    s.at++;
                    continue;
                }
            }
            any = true;
            std::size_t i = s.at;
            while (i < s.end && s.buf[i] != '\n' && s.buf[i] != '\r') i++;
            line.append(s.buf.data() + s.at, i - s.at);
            s.at = i;
            if (i < s.end) {
                s.skip_lf = s.buf[i] == '\r';
                s.at++;
                return line;
            }
        }
    }
    Nullable<String> readAllAsString() {
        auto lk = open();
        State &s = state();
        String all;
        do {
            if (s.skip_lf && s.at < s.end) {
                if (s.buf[s.at] == '\n') s.at++;
                s.skip_lf = false;
            }
            all.append(s.buf.data() + s.at, s.end - s.at);
            s.at = s.end;
        } while (fill(s));
        return all;
    }
    void close() override {
        std::lock_guard<std::recursive_mutex> lk(state_->m);
        if (state_->closed) return;
        state_->closed = true;
        state().in.close();
    }

    BufferedReader *coil_clone() const override { return new BufferedReader(*this); }
    const char *coil_class_name() const override { return coil_qualified; }
    bool coil_eq(const BufferedReader &o) const { return state_ == o.state_; }
    Nullable<Boolean> equals(const Nullable<BufferedReader> &o) { return !o.is_null() && coil_eq(o.unchecked()); }

private:
    struct State : HandleState {
        InputStream in;
        std::vector<char> buf = std::vector<char>(8192);
        std::size_t at = 0, end = 0;
        bool skip_lf = false;
        explicit State(InputStream i) : in(std::move(i)) {}
    };
    State &state() const { return static_cast<State &>(*state_); }
    static bool fill(State &s) {
        s.at = 0;
        s.end = s.in.coil_read(s.buf.data(), s.buf.size());
        return s.end > 0;
    }
};

// ---- Path -----------------------------------------------------------------------

// java.nio.file.Path: a value. It keeps its text with single '/' separators
// and none at the end.
class Path : public Object {
public:
    static constexpr const char *coil_qualified = "coil.io.Path";
    Path() = default;
    explicit Path(const String &text) : p_(clean(text)) {}

    static Nullable<Path> of(const Nullable<String> &first, const Nullable<util::List<String>> &more) {
        String text = rt::need(first, "Path.of() argument is null");
        if (!more.is_null()) {
            for (const auto &part : more.unchecked().coil_items()) {
                const String &s = rt::need(part, "Path.of() argument is null");
                if (!s.empty()) text += (text.empty() ? "" : "/") + s;
            }
        }
        return Path(text);
    }

    Nullable<Path> resolve(const Nullable<Path> &other) const {
        const Path &o = rt::need(other, "resolve() argument is null");
        if (o.absolute() || p_.empty()) return o;
        if (o.p_.empty()) return *this;
        return Path(p_ + (p_.back() == '/' ? "" : "/") + o.p_);
    }
    Nullable<Path> resolve(const Nullable<String> &other) const {
        return resolve(Nullable<Path>(Path(rt::need(other, "resolve() argument is null"))));
    }
    Nullable<Path> getParent() const {
        std::size_t root = root_length(p_), slash = p_.rfind('/');
        if (p_.size() == root) return {};
        if (slash == String::npos || slash < root) return root ? Nullable<Path>(Path(p_.substr(0, root))) : Nullable<Path>();
        return Path(p_.substr(0, slash));
    }
    Nullable<Path> getFileName() const {
        std::vector<String> n = names();
        if (!n.empty()) return Path(n.back());
        return p_.empty() ? Nullable<Path>(*this) : Nullable<Path>();
    }
    Nullable<Path> toAbsolutePath() const {
        if (absolute()) return *this;
        return Path(boot::files::working_dir()).resolve(Nullable<Path>(*this));
    }
    // Removes "." and what ".." undoes, by the text alone.
    Nullable<Path> normalize() const {
        std::size_t root = root_length(p_);
        std::vector<String> out;
        for (const String &n : names()) {
            if (n == ".") continue;
            if (n != "..") out.push_back(n);
            else if (!out.empty() && out.back() != "..") out.pop_back();
            else if (!root) out.push_back(n);
        }
        String text = p_.substr(0, root);
        for (std::size_t i = 0; i < out.size(); i++) text += (i ? "/" : "") + out[i];
        return Path(text);
    }
    // By whole parts: "/a/bc" does not start with "/a/b".
    Nullable<Boolean> startsWith(const Nullable<Path> &other) const {
        const Path &o = rt::need(other, "startsWith() argument is null");
        if (o.p_.empty() || p_.empty()) return o.p_ == p_;
        if (p_.substr(0, root_length(p_)) != o.p_.substr(0, root_length(o.p_))) return false;
        std::vector<String> mine = names(), theirs = o.names();
        return theirs.size() <= mine.size() && std::equal(theirs.begin(), theirs.end(), mine.begin());
    }

    const String &coil_text() const { return p_; }
    String coil_str() const { return p_; }
    bool coil_eq(const Path &o) const { return p_ == o.p_; }
    Int coil_cmp(const Path &o) const {
        int c = p_.compare(o.p_);
        return c < 0 ? -1 : c > 0 ? 1 : 0;
    }
    Int coil_hash() const { return rt::jhash(p_); }
    Nullable<String> toString() const { return p_; }
    Nullable<Int> hashCode() const { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<Path> &o) const { return !o.is_null() && coil_eq(o.unchecked()); }
    Nullable<Int> compareTo(const Nullable<Path> &o) const {
        return coil_cmp(rt::need(o, "compareTo() argument is null"));
    }

private:
    // "/", and on Windows "C:/", "C:" or "//server/share".
    static std::size_t root_length(const String &p) {
#ifdef _WIN32
        if (p.size() > 1 && p[1] == ':') return p.size() > 2 && p[2] == '/' ? 3 : 2;
        if (p.compare(0, 2, "//") == 0) {
            std::size_t server = p.find('/', 2);
            std::size_t share = server == String::npos ? server : p.find('/', server + 1);
            return share == String::npos ? p.size() : share;
        }
#endif
        return !p.empty() && p[0] == '/' ? 1 : 0;
    }
    bool absolute() const {
        std::size_t root = root_length(p_);
#ifdef _WIN32
        if (root == 2 && p_[1] == ':') return false; // "C:x" is in C:'s directory
#endif
        return root > 0;
    }
    static String clean(const String &text) {
        String in = text, out;
        std::size_t keep = 0;
#ifdef _WIN32
        std::replace(in.begin(), in.end(), '\\', '/');
        if (in.compare(0, 2, "//") == 0) keep = 2;
#endif
        out = in.substr(0, keep);
        for (std::size_t i = keep; i < in.size(); i++) {
            if (in[i] != '/' || out.empty() || out.back() != '/') out += in[i];
        }
        while (out.size() > root_length(out) && out.back() == '/') out.pop_back();
        return out;
    }
    std::vector<String> names() const {
        std::vector<String> out;
        std::size_t i = root_length(p_);
        while (i < p_.size()) {
            std::size_t slash = p_.find('/', i);
            if (slash == String::npos) slash = p_.size();
            if (slash > i) out.push_back(p_.substr(i, slash - i));
            i = slash + 1;
        }
        return out;
    }

    String p_;
};

// ---- Files ----------------------------------------------------------------------

// java.nio.file.Files.
class Files {
public:
    static Nullable<Boolean> exists(const Nullable<Path> &p) { return detail::info(text(p)).exists; }
    static Nullable<Boolean> isDirectory(const Nullable<Path> &p) { return detail::info(text(p)).dir; }
    static Nullable<Boolean> isRegularFile(const Nullable<Path> &p) { return detail::info(text(p)).file; }
    static Nullable<Int> size(const Nullable<Path> &p) { return static_cast<Int>(detail::existing(text(p)).size); }
    static Nullable<util::Instant> getLastModifiedTime(const Nullable<Path> &p) {
        detail::Info i = detail::existing(text(p));
        return util::Instant::make(i.seconds, i.nanos);
    }

    static Nullable<String> readString(const Nullable<Path> &p) {
        detail::File file(text(p), detail::File::Read);
        String all;
        std::vector<char> buf(detail::chunk);
        while (std::size_t n = file.read(buf.data(), buf.size())) all.append(buf.data(), n);
        return all;
    }
    static Nullable<util::List<String>> readAllLines(const Nullable<Path> &p) {
        BufferedReader in{Nullable<InputStream>(InputStream(std::make_shared<detail::FileSource>(text(p))))};
        util::List<String> lines;
        for (Nullable<String> line = in.readLine(); !line.is_null(); line = in.readLine()) lines.add(line);
        return lines;
    }
    static Nullable<Path> writeString(const Nullable<Path> &p, const Nullable<String> &s) {
        const String &content = rt::need(s, "writeString() text is null");
        detail::File file(text(p), detail::File::Replace);
        file.write(content.data(), content.size());
        return p;
    }
    static Nullable<InputStream> newInputStream(const Nullable<Path> &p) {
        return InputStream(std::make_shared<detail::FileSource>(text(p)));
    }
    static Nullable<OutputStream> newOutputStream(const Nullable<Path> &p) {
        return OutputStream(std::make_shared<detail::FileSink>(text(p)));
    }

    static Nullable<Path> createDirectory(const Nullable<Path> &p) {
        detail::make_dir(text(p));
        return p;
    }
    static Nullable<Path> createDirectories(const Nullable<Path> &p) {
        const String &path = text(p);
        for (std::size_t i = path.find('/', 1);; i = path.find('/', i + 1)) {
            String dir = path.substr(0, i);
            detail::Info there = detail::info(dir);
            if (there.exists && !there.dir) fail("FileAlreadyExistsException", dir);
            if (!there.exists && boot::files::make_dir(dir) != 0 && !detail::info(dir).dir) detail::make_dir(dir);
            if (i == String::npos) break;
        }
        return p;
    }
    static void delete_(const Nullable<Path> &p) { detail::remove(text(p), detail::existing(text(p), false)); }
    static Nullable<Boolean> deleteIfExists(const Nullable<Path> &p) {
        detail::Info i = detail::info(text(p), false);
        if (!i.exists && detail::problem_of(i.error) == detail::Problem::Missing) return false;
        delete_(p);
        return true;
    }

    // Replaces the target, like Java's REPLACE_EXISTING.
    static Nullable<Path> move(const Nullable<Path> &source, const Nullable<Path> &target) {
        const String &from = text(source), &to = text(target);
        detail::Info a = detail::existing(from, false), b = detail::info(to, false);
        if (b.exists) {
            if (a.device == b.device && a.inode == b.inode) return target;
            // An empty directory, or a file in the way of a directory.
            if ((b.dir && !b.link) || a.dir) detail::remove(to, b);
        }
#ifdef _WIN32
        if (!MoveFileExW(boot::files::wide(from).c_str(), boot::files::wide(to).c_str(),
                         MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED)) {
            detail::file_error(from);
        }
#else
        if (std::rename(from.c_str(), to.c_str()) != 0) {
            int error = errno;
            if (error != EXDEV || !a.file) detail::file_error(error == ENOENT ? to : from, error);
            // Across file systems: copy, then delete.
            if (b.exists && !b.dir) detail::remove(to, b);
            copy(source, target);
            delete_(source);
        }
#endif
        return target;
    }
    // Like Java without options: the target must not exist, and a directory is
    // copied without what is in it.
    static Nullable<Path> copy(const Nullable<Path> &source, const Nullable<Path> &target) {
        const String &from = text(source), &to = text(target);
        detail::Info a = detail::existing(from), b = detail::info(to, false);
        if (b.exists) {
            if (a.device == b.device && a.inode == b.inode) return target;
            fail("FileAlreadyExistsException", to);
        }
        if (a.dir) {
            detail::make_dir(to);
            return target;
        }
        detail::File in(from, detail::File::Read);
        detail::File out(to, detail::File::CreateNew, a.permissions);
        std::vector<char> buf(detail::chunk);
        while (std::size_t n = in.read(buf.data(), buf.size())) out.write(buf.data(), n);
        return target;
    }
    static Nullable<Int> copy(const Nullable<InputStream> &source, const Nullable<Path> &target) {
        InputStream in = rt::need(source, "copy() stream is null");
        OutputStream out(std::make_shared<detail::FileSink>(text(target), detail::File::CreateNew));
        return in.transferTo(out);
    }

    // What is in a directory, sorted.
    static Nullable<util::List<Path>> list(const Nullable<Path> &p) {
        const String &dir = text(p);
        if (!detail::existing(dir).dir) fail("NotDirectoryException", dir);
        std::vector<Path> found;
        for (const String &n : detail::names(dir)) found.push_back(child(p.unchecked(), n));
        return sorted(found);
    }
    // The start and everything below it, sorted; links are not followed.
    static Nullable<util::List<Path>> walk(const Nullable<Path> &p) {
        detail::Info start = detail::existing(text(p), false);
        std::vector<Path> found{p.unchecked()};
        if (start.dir && !start.link) {
            for (std::size_t i = 0; i < found.size(); i++) {
                Path dir = found[i];
                detail::Info info = detail::info(dir.coil_text(), false);
                if (!info.dir || info.link) continue;
                for (const String &n : detail::names(dir.coil_text())) found.push_back(child(dir, n));
            }
        }
        return sorted(found);
    }

private:
    static const String &text(const Nullable<Path> &p) {
        const String &s = rt::need(p, "path is null").coil_text();
        if (s.find('\0') != String::npos) fail("FileSystemException", "Nul character not allowed");
        return s;
    }
    static Path child(const Path &dir, const String &name) { return dir.resolve(Nullable<String>(name)).unchecked(); }
    static util::List<Path> sorted(std::vector<Path> &found) {
        std::sort(found.begin(), found.end(), [](const Path &a, const Path &b) { return a.coil_text() < b.coil_text(); });
        util::List<Path> out;
        for (const Path &path : found) out.add(Nullable<Path>(path));
        return out;
    }
};

// ---- Resources ------------------------------------------------------------------

// Spring's Resource. A project class can implement it.
class Resource : public virtual Poly {
public:
    virtual Nullable<Boolean> exists() = 0;
    virtual Nullable<Int> contentLength() = 0;
    virtual Nullable<util::Instant> lastModified() = 0;
    virtual Nullable<String> getFilename() = 0;
    virtual Nullable<InputStream> getInputStream() = 0;
    Resource *coil_clone() const override = 0;
};

class FileSystemResource : public Resource, public Object {
public:
    static constexpr const char *coil_qualified = "coil.io.FileSystemResource";
    FileSystemResource() = default;
    explicit FileSystemResource(const Nullable<String> &path)
        : path_(rt::need(path, "Path must not be null")) {}
    explicit FileSystemResource(const Nullable<Path> &path) : path_(rt::need(path, "Path must not be null")) {}

    Nullable<Boolean> exists() override { return detail::info(path_.coil_text()).exists; }
    Nullable<Int> contentLength() override { return static_cast<Int>(there().size); }
    Nullable<util::Instant> lastModified() override {
        detail::Info i = there();
        return util::Instant::make(i.seconds, i.nanos);
    }
    Nullable<String> getFilename() override {
        Nullable<Path> name = path_.getFileName();
        return name.is_null() ? Nullable<String>(String()) : Nullable<String>(name.unchecked().coil_text());
    }
    Nullable<InputStream> getInputStream() override {
        there();
        return InputStream(std::make_shared<detail::FileSource>(path_.coil_text()));
    }
    // Open for reading, for the server. Spring's FileNotFoundException if it can't be.
    std::shared_ptr<detail::File> coil_open() const {
        there();
        return std::make_shared<detail::File>(path_.coil_text(), detail::File::Read);
    }

    FileSystemResource *coil_clone() const override { return new FileSystemResource(*this); }
    const Object &coil_obj() const override { return *this; }
    const char *coil_class_name() const override { return coil_qualified; }
    String coil_str() override { return "file [" + path_.toAbsolutePath().unchecked().coil_text() + "]"; }
    Int coil_hash() override { return path_.coil_hash(); }
    bool coil_equals(const ObjView &o) override {
        const auto *other = o.template as<FileSystemResource>();
        return other && other->path_.coil_eq(path_);
    }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<FileSystemResource> &o) {
        return !o.is_null() && o.unchecked().path_.coil_eq(path_);
    }

private:
    // Spring's FileNotFoundException, which contentLength() and the others
    // throw for a missing file.
    detail::Info there() const {
        detail::Info i = detail::info(path_.coil_text());
        if (!i.exists) fail("FileNotFoundException", path_.coil_text() + " (" + detail::error_text(i.error) + ")");
        if (i.dir) fail("FileNotFoundException", path_.coil_text() + " (Is a directory)");
        return i;
    }

    Path path_;
};

} // namespace io

template <>
struct is_poly<io::Resource> : std::true_type {};

} // namespace coil
