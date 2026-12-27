// Request bodies that are read after the filters, and coil.web.MultipartFile:
// the multipart/form-data parser (RFC 7578) and the temporary files that hold
// uploads. Included by <coil/web/web.hpp>.
#pragma once

#include <coil/runtime.hpp>
#include <coil/boot/convert.hpp>
#include <coil/io/io.hpp>

#include <algorithm>
#include <cstdint>
#include <memory>
#include <mutex>
#include <random>
#include <vector>

#ifndef _WIN32
#include <fcntl.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace coil {
namespace web {
namespace detail {

// The settings for request bodies. Sizes are in bytes, -1: no limit.
struct UploadLimits {
    std::int64_t max_file = 1024 * 1024;           // coil.servlet.multipart.max-file-size
    std::int64_t max_request = 10 * 1024 * 1024;   // coil.servlet.multipart.max-request-size
    std::int64_t threshold = 0;                    // coil.servlet.multipart.file-size-threshold
    std::int64_t max_form = 2 * 1024 * 1024;       // server.tomcat.max-http-form-post-size
    std::int64_t max_swallow = 2 * 1024 * 1024;    // server.tomcat.max-swallow-size
    std::int64_t max_parts = 50;                   // server.tomcat.max-part-count
    std::int64_t max_part_header = 512;            // server.tomcat.max-part-header-size
    std::int64_t timeout_ms = 60 * 1000;           // server.tomcat.connection-timeout
    String location;                               // coil.servlet.multipart.location
};

inline bool over(std::uint64_t n, std::int64_t limit) { return limit >= 0 && n > static_cast<std::uint64_t>(limit); }

// A request that can't be handled as it is: the exception that handlers see,
// and the status it answers if none does.
struct RequestError : Panic {
    RequestError(Int status_, const String &type, const String &msg) : Panic(type + ": " + msg), status(status_) {}
    Int status;
};

// The body stopped coming: the client left, or was too slow. Not a
// std::exception, so that only the dispatcher sees it.
struct BodyAborted {
    Int status;
};

[[noreturn]] inline void too_large() {
    throw RequestError(413, "MaxUploadSizeExceededException", "Maximum upload size exceeded");
}
[[noreturn]] inline void bad_multipart() {
    throw RequestError(400, "MultipartException", "Failed to parse multipart servlet request");
}

// Takes the framing off a body as its bytes come: by Content-Length or chunked.
class BodyDecoder {
public:
    BodyDecoder() = default;
    static BodyDecoder sized(std::uint64_t length) {
        BodyDecoder d;
        d.left_ = length;
        d.state_ = length ? Data : Done;
        return d;
    }
    static BodyDecoder chunked() {
        BodyDecoder d;
        d.chunked_ = true;
        d.state_ = Size;
        return d;
    }

    // Takes from in[0, n) and writes at most `cap` bytes of the body to `out`.
    // False if the chunks are malformed.
    bool feed(const char *in, std::size_t n, std::size_t &used, char *out, std::size_t cap, std::size_t &got) {
        used = got = 0;
        while (used < n && state_ != Done) {
            if (state_ == Data) {
                std::size_t take = static_cast<std::size_t>(std::min<std::uint64_t>(left_, std::min(n - used, cap - got)));
                if (!take) break; // `out` is full
                std::memcpy(out + got, in + used, take);
                used += take;
                got += take;
                left_ -= take;
                decoded_ += take;
                if (!left_) state_ = chunked_ ? DataCr : Done;
                continue;
            }
            char c = in[used++];
            if (state_ == DataCr || state_ == DataLf) {
                if (c != (state_ == DataCr ? '\r' : '\n')) return false;
                state_ = state_ == DataCr ? DataLf : Size;
                continue;
            }
            if (line_.size() >= 4096 || (state_ == Trailer && ++trailer_ > 16 * 1024)) return false;
            line_ += c;
            if (c != '\n' || line_.size() < 2 || line_[line_.size() - 2] != '\r') continue;
            line_.resize(line_.size() - 2);
            if (state_ == Trailer) {
                if (line_.empty()) state_ = Done;
            } else {
                String size = boot::detail::trim(line_.substr(0, line_.find(';')));
                if (size.empty() || size.size() > 15 || size.find_first_not_of("0123456789abcdefABCDEF") != String::npos) {
                    return false;
                }
                left_ = std::stoull(size, nullptr, 16);
                state_ = left_ ? Data : Trailer;
            }
            line_.clear();
        }
        return true;
    }

    bool done() const { return state_ == Done; }
    bool is_chunked() const { return chunked_; }
    // The body as far as it is known: what has come, and what is promised.
    std::uint64_t announced() const { return decoded_ + (state_ == Data ? left_ : 0); }
    // What Content-Length says is still to come; 0 for chunks.
    std::uint64_t remaining() const { return chunked_ ? 0 : left_; }

private:
    enum State { Size, Data, DataCr, DataLf, Trailer, Done };
    State state_ = Done;
    bool chunked_ = false;
    std::uint64_t left_ = 0, decoded_ = 0;
    std::size_t trailer_ = 0;
    String line_;
};

// A body that hasn't been read yet.
class BodySource {
public:
    virtual ~BodySource() = default;
    // Waits for the next bytes; 0 at the end. Throws BodyAborted or RequestError.
    virtual std::size_t read(char *buf, std::size_t n) = 0;
    // The Content-Length, or -1 for chunks.
    virtual std::int64_t length() const = 0;
};

// ---- Temporary files ------------------------------------------------------------

inline String temp_directory() {
#ifdef _WIN32
    wchar_t buf[MAX_PATH + 2];
    DWORD n = GetTempPathW(MAX_PATH + 1, buf);
    return n ? boot::files::narrow(std::wstring(buf, n).c_str()) : String(".");
#else
    const char *d = std::getenv("TMPDIR");
    return d && *d ? String(d) : String("/tmp");
#endif
}

inline String random_name() {
    std::random_device random;
    char name[48];
    std::snprintf(name, sizeof name, "coil-upload-%08x%08x%08x", random(), random(), random());
    return name;
}

// A file that only this process's user can read, and that is gone when it is
// closed unless it was moved. Where the system allows, also after a crash:
// Linux's O_TMPFILE gives it no name at all, and Windows deletes a file marked
// for deletion when the process's handles close. Elsewhere it has a name that
// the destructor removes.
class TempFile {
public:
    explicit TempFile(const String &dir) {
        if (!io::detail::info(dir).dir) {
            io::fail("IOException", "The temporary upload location [" + dir + "] is not valid");
        }
#ifdef _WIN32
        name_ = dir + "/" + random_name() + ".tmp";
        h_ = CreateFileW(boot::files::wide(name_).c_str(), GENERIC_READ | GENERIC_WRITE | DELETE, FILE_SHARE_DELETE,
                         nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h_ == INVALID_HANDLE_VALUE) io::detail::file_error(name_);
        delete_on_close(true);
#else
#ifdef O_TMPFILE
        fd_ = ::open(dir.c_str(), O_TMPFILE | O_RDWR | O_CLOEXEC, 0600);
        if (fd_ >= 0) return;
#endif
        String pattern = dir + "/coil-upload-XXXXXX";
        fd_ = ::mkstemp(&pattern[0]); // 0600, O_EXCL
        if (fd_ < 0) io::detail::file_error(pattern);
        ::fcntl(fd_, F_SETFD, FD_CLOEXEC);
        name_ = pattern;
#endif
    }
    TempFile(const TempFile &) = delete;
    TempFile &operator=(const TempFile &) = delete;
    ~TempFile() {
#ifdef _WIN32
        if (h_ != INVALID_HANDLE_VALUE) CloseHandle(h_);
#else
        if (!name_.empty()) ::unlink(name_.c_str());
        if (fd_ >= 0) ::close(fd_);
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

    std::size_t read_at(std::uint64_t at, char *buf, std::size_t n) {
#ifdef _WIN32
        OVERLAPPED o{};
        o.Offset = static_cast<DWORD>(at);
        o.OffsetHigh = static_cast<DWORD>(at >> 32);
        DWORD got = 0;
        if (!ReadFile(h_, buf, static_cast<DWORD>(std::min<std::size_t>(n, 1 << 30)), &got, &o)) {
            if (GetLastError() != ERROR_HANDLE_EOF) broken();
        }
        return got;
#else
        for (;;) {
            auto got = ::pread(fd_, buf, n, static_cast<off_t>(at));
            if (got >= 0) return static_cast<std::size_t>(got);
            if (errno != EINTR) broken();
        }
#endif
    }

    // Becomes `target`, replacing it. False if it can't without copying, as
    // across file systems.
    bool move_to(const String &target) {
#ifdef _WIN32
        std::wstring to = boot::files::wide(target);
        wchar_t full[32768];
        DWORD length = GetFullPathNameW(to.c_str(), 32768, full, nullptr);
        if (!length || length >= 32768) return false;
        std::vector<std::uint64_t> space((sizeof(FILE_RENAME_INFO) + length * sizeof(wchar_t)) / 8 + 2);
        auto *info = reinterpret_cast<FILE_RENAME_INFO *>(space.data());
        info->ReplaceIfExists = TRUE;
        info->FileNameLength = length * sizeof(wchar_t);
        std::memcpy(info->FileName, full, length * sizeof(wchar_t));
        delete_on_close(false);
        if (SetFileInformationByHandle(h_, FileRenameInfo, info, static_cast<DWORD>(space.size() * 8))) {
            CloseHandle(h_);
            h_ = INVALID_HANDLE_VALUE;
            return true;
        }
        delete_on_close(true);
        return false;
#else
        ::fchmod(fd_, created_mode()); // as a file that the program creates
        if (!name_.empty()) {
            if (::rename(name_.c_str(), target.c_str()) == 0) {
                name_.clear();
                return true;
            }
        } else {
            // A file without a name gets one through /proc.
            String from = "/proc/self/fd/" + rt::str(Int(fd_));
            if (link(from, target)) return true;
            if (errno == EEXIST) {
                String beside = target + "." + random_name();
                if (link(from, beside)) {
                    if (::rename(beside.c_str(), target.c_str()) == 0) return true;
                    ::unlink(beside.c_str());
                }
            }
        }
        ::fchmod(fd_, 0600);
        return false;
#endif
    }

private:
    [[noreturn]] void broken() const {
        io::fail("IOException", "temporary upload file: " + io::detail::error_text(io::detail::last_error()));
    }
#ifdef _WIN32
    void delete_on_close(bool on) {
        FILE_DISPOSITION_INFO d{};
        d.DeleteFile = on;
        SetFileInformationByHandle(h_, FileDispositionInfo, &d, sizeof d);
    }
    HANDLE h_ = INVALID_HANDLE_VALUE;
#else
    static bool link(const String &from, const String &to) {
        return ::linkat(AT_FDCWD, from.c_str(), AT_FDCWD, to.c_str(), AT_SYMLINK_FOLLOW) == 0;
    }
    // 0666 less the umask, which only /proc tells without changing it.
    static mode_t created_mode() {
        static const mode_t mode = [] {
            mode_t mask = 022;
            if (std::FILE *f = std::fopen("/proc/self/status", "r")) {
                char line[256];
                unsigned value;
                while (std::fgets(line, sizeof line, f)) {
                    if (std::sscanf(line, "Umask: %o", &value) == 1) mask = static_cast<mode_t>(value);
                }
                std::fclose(f);
            }
            return static_cast<mode_t>(0666 & ~mask);
        }();
        return mode;
    }
    int fd_ = -1;
#endif
    String name_;
};

// ---- Parts ----------------------------------------------------------------------

// One part of a multipart body. A MultipartFile is a handle on it.
struct Upload {
    String name, filename, content_type;
    bool is_file = false, has_type = false;
    std::uint64_t size = 0;

    std::mutex m;
    String memory; // the content, unless there is a `file`
    std::unique_ptr<TempFile> file;
    bool moved = false, released = false;

    // The request has ended.
    void release() {
        std::lock_guard<std::mutex> lk(m);
        released = true;
        file.reset();
        String().swap(memory);
    }
    void check() const { // with `m` held
        if (released) io::fail("IOException", "The uploaded file is gone: its request has ended");
        if (moved) io::fail("IOException", "The uploaded file has been moved: " + name);
    }
    std::size_t read_at(std::uint64_t at, char *buf, std::size_t n) {
        std::lock_guard<std::mutex> lk(m);
        check();
        if (file) return file->read_at(at, buf, n);
        if (at >= memory.size()) return 0;
        n = std::min<std::size_t>(n, memory.size() - static_cast<std::size_t>(at));
        std::memcpy(buf, memory.data() + at, n);
        return n;
    }
};

struct UploadSource final : io::Source {
    std::shared_ptr<Upload> upload;
    std::uint64_t at = 0;
    explicit UploadSource(std::shared_ptr<Upload> u) : upload(std::move(u)) {}
    std::size_t read(char *buf, std::size_t n) override {
        std::size_t got = upload->read_at(at, buf, n);
        at += got;
        return got;
    }
};

// ---- multipart/form-data --------------------------------------------------------

// The parameters of a header such as `form-data; name="a"; filename="b.txt"`,
// their names in lower case. Quoted values take \" and \\ only, so that a
// backslash in a Windows path stays.
inline std::vector<std::pair<String, String>> header_params(const String &value) {
    std::vector<std::pair<String, String>> out;
    std::size_t i = value.find(';');
    while (i < value.size()) {
        std::size_t key = ++i;
        while (i < value.size() && value[i] != '=' && value[i] != ';') i++;
        String name = boot::detail::lower(boot::detail::trim(value.substr(key, i - key)));
        String v;
        if (i < value.size() && value[i] == '=') {
            i++;
            while (i < value.size() && (value[i] == ' ' || value[i] == '\t')) i++;
            if (i < value.size() && value[i] == '"') {
                for (i++; i < value.size() && value[i] != '"'; i++) {
                    if (value[i] == '\\' && i + 1 < value.size() && (value[i + 1] == '"' || value[i + 1] == '\\')) i++;
                    v += value[i];
                }
                while (i < value.size() && value[i] != ';') i++;
            } else {
                std::size_t from = i;
                while (i < value.size() && value[i] != ';') i++;
                v = boot::detail::trim(value.substr(from, i - from));
            }
        }
        if (!name.empty()) out.emplace_back(std::move(name), std::move(v));
    }
    return out;
}

// RFC 5987's charset'language'percent-encoded, for UTF-8 and ISO-8859-1.
inline bool extended_value(const String &v, String &out) {
    std::size_t first = v.find('\''), second = first == String::npos ? first : v.find('\'', first + 1);
    if (second == String::npos) return false;
    String charset = boot::detail::lower(v.substr(0, first));
    if (charset != "utf-8" && charset != "iso-8859-1") return false;
    auto hex = [](char c) {
        return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
    };
    String bytes;
    for (std::size_t i = second + 1; i < v.size(); i++) {
        if (v[i] == '%' && i + 2 < v.size() && hex(v[i + 1]) >= 0 && hex(v[i + 2]) >= 0) {
            bytes += static_cast<char>(hex(v[i + 1]) * 16 + hex(v[i + 2]));
            i += 2;
        } else {
            bytes += v[i];
        }
    }
    if (charset == "utf-8") {
        out = std::move(bytes);
        return true;
    }
    out.clear();
    for (unsigned char c : bytes) {
        if (c < 0x80) {
            out += static_cast<char>(c);
        } else {
            out += static_cast<char>(0xC0 | (c >> 6));
            out += static_cast<char>(0x80 | (c & 0x3F));
        }
    }
    return true;
}

class MultipartParser {
public:
    MultipartParser(BodySource &source, const UploadLimits &limits, const String &content_type)
        : source_(source), limits_(limits) {
        for (const auto &p : header_params(content_type)) {
            if (p.first == "boundary") boundary_ = p.second;
        }
    }

    // Every part with a name goes to `parts`; those without a filename are
    // form fields too, and go to `params`.
    void parse(std::vector<std::shared_ptr<Upload>> &parts, std::vector<std::pair<String, String>> &params) {
        if (boundary_.empty() || boundary_.size() > 200) bad_multipart();
        std::int64_t length = source_.length();
        if (length >= 0 && over(static_cast<std::uint64_t>(length), limits_.max_request)) too_large();
        String delimiter = "\r\n--" + boundary_;
        buf_ = "\r\n"; // the first delimiter may start the body
        bool last = next(delimiter, [](const char *, std::size_t) {}); // the preamble
        std::int64_t count = 0;
        std::uint64_t form = 0;
        String location = limits_.location.empty() ? temp_directory() : limits_.location;
        while (!last) {
            if (over(static_cast<std::uint64_t>(++count), limits_.max_parts)) too_large();
            auto part = std::make_shared<Upload>();
            bool named = headers(*part);
            last = next(delimiter, [&](const char *data, std::size_t n) {
                if (!named) return;
                part->size += n;
                if (over(part->size, limits_.max_file)) too_large();
                if (!part->is_file) {
                    if (over(form += n, limits_.max_form)) too_large();
                    part->memory.append(data, n);
                    return;
                }
                if (!part->file) {
                    if (!over(part->size, limits_.threshold)) {
                        part->memory.append(data, n);
                        return;
                    }
                    part->file = std::make_unique<TempFile>(location);
                    part->file->write(part->memory.data(), part->memory.size());
                    String().swap(part->memory);
                }
                part->file->write(data, n);
            });
            if (!named) continue;
            if (!part->is_file) params.emplace_back(part->name, part->memory);
            parts.push_back(std::move(part));
        }
        // The epilogue: nothing, as a rule.
        do {
            buf_.clear();
        } while (more());
    }

private:
    // Reads more of the body onto buf_. False at its end.
    bool more() {
        char chunk[64 * 1024];
        std::size_t n = source_.read(chunk, sizeof chunk);
        if (over(total_ += n, limits_.max_request)) too_large();
        buf_.append(chunk, n);
        return n > 0;
    }
    // Until buf_ has `n` bytes.
    void need(std::size_t n) {
        while (buf_.size() < n) {
            if (!more()) bad_multipart();
        }
    }

    // Gives `content` what comes before the next delimiter line. True if that
    // delimiter is the closing one.
    template <class F>
    bool next(const String &delimiter, F &&content) {
        std::size_t from = 0;
        for (;;) {
            std::size_t at = buf_.find(delimiter, from);
            if (at == String::npos) {
                // All but what could start a delimiter.
                std::size_t keep = delimiter.size() - 1;
                if (buf_.size() > keep) {
                    content(buf_.data(), buf_.size() - keep);
                    buf_.erase(0, buf_.size() - keep);
                }
                from = 0;
                if (!more()) bad_multipart();
                continue;
            }
            std::size_t after = at + delimiter.size(), end = 0;
            bool closing = false;
            need(after + 2);
            if (buf_[after] == '-' && buf_[after + 1] == '-') {
                closing = true;
                end = after + 2;
            } else {
                std::size_t i = after; // transport padding, then the line's end
                while ((buf_[i] == ' ' || buf_[i] == '\t') && i - after < 64) need(++i + 1);
                need(i + 2);
                if (buf_[i] == '\r' && buf_[i + 1] == '\n') end = i + 2;
            }
            if (!end) { // content that only looks like a delimiter
                from = at + 1;
                continue;
            }
            content(buf_.data(), at);
            buf_.erase(0, end);
            return closing;
        }
    }

    // Reads a part's headers. False if it isn't a named form-data part.
    bool headers(Upload &part) {
        bool named = false;
        std::size_t bytes = 0;
        for (;;) {
            std::size_t eol;
            while ((eol = buf_.find("\r\n")) == String::npos) {
                if (over(bytes + buf_.size(), limits_.max_part_header)) too_large();
                if (!more()) bad_multipart();
            }
            if (eol == 0) {
                buf_.erase(0, 2);
                return named;
            }
            if (over(bytes += eol + 2, limits_.max_part_header)) too_large();
            String line = buf_.substr(0, eol);
            buf_.erase(0, eol + 2);
            std::size_t colon = line.find(':');
            if (colon == String::npos) bad_multipart();
            String key = boot::detail::lower(line.substr(0, colon));
            String value = boot::detail::trim(line.substr(colon + 1));
            if (key == "content-type") {
                part.content_type = value;
                part.has_type = true;
            } else if (key == "content-disposition" &&
                       boot::detail::lower(boot::detail::trim(value.substr(0, value.find(';')))) == "form-data") {
                bool extended = false;
                for (const auto &p : header_params(value)) {
                    if (p.first == "name") {
                        part.name = p.second;
                        named = true;
                    } else if (p.first == "filename" && !extended) {
                        part.filename = p.second;
                        part.is_file = true;
                    } else if (p.first == "filename*" && extended_value(p.second, part.filename)) {
                        part.is_file = extended = true;
                    }
                }
            }
        }
    }

    BodySource &source_;
    const UploadLimits &limits_;
    String boundary_, buf_;
    std::uint64_t total_ = 0;
};

} // namespace detail

// Spring's MultipartFile: an uploaded file, a handle that lasts as long as its
// request.
class MultipartFile : public Object {
public:
    static constexpr bool coil_handle = true;
    static constexpr const char *coil_qualified = "coil.web.MultipartFile";
    MultipartFile() = default;
    explicit MultipartFile(std::shared_ptr<detail::Upload> u) : u_(std::move(u)) {}

    Nullable<String> getName() { return u_->name; }
    Nullable<String> getOriginalFilename() { return u_->filename; }
    Nullable<String> getContentType() { return u_->has_type ? Nullable<String>(u_->content_type) : Nullable<String>(); }
    Nullable<Boolean> isEmpty() { return u_->size == 0; }
    Nullable<Int> getSize() { return static_cast<Int>(u_->size); }
    Nullable<io::InputStream> getInputStream() {
        {
            std::lock_guard<std::mutex> lk(u_->m);
            u_->check();
        }
        return io::InputStream(std::make_shared<detail::UploadSource>(u_));
    }
    // Moves the temporary file where it can, else copies. Replaces the target.
    void transferTo(const Nullable<io::Path> &target) {
        const String &to = rt::need(target, "transferTo() argument is null").coil_text();
        if (to.find('\0') != String::npos) io::fail("FileSystemException", "Nul character not allowed");
        std::lock_guard<std::mutex> lk(u_->m);
        if (u_->moved) throw Panic("IllegalStateException: File has already been moved - cannot be transferred again");
        u_->check();
        if (u_->file && u_->file->move_to(to)) {
            u_->file.reset();
            u_->moved = true;
            return;
        }
        boot::files::remove_file(to); // not written through, if it is a link
        io::detail::File out(to, io::detail::File::Replace);
        try {
            if (!u_->file) {
                out.write(u_->memory.data(), u_->memory.size());
            } else {
                std::vector<char> buf(io::detail::chunk);
                std::uint64_t at = 0;
                while (std::size_t n = u_->file->read_at(at, buf.data(), buf.size())) {
                    out.write(buf.data(), n);
                    at += n;
                }
            }
        } catch (const std::exception &) { // no half a file
            out.close();
            boot::files::remove_file(to);
            throw;
        }
        if (u_->file) { // as after a move: the same on every system
            u_->file.reset();
            u_->moved = true;
        }
    }

    String coil_str() const { return "MultipartFile[" + u_->name + "]"; }
    bool coil_eq(const MultipartFile &o) const { return u_ == o.u_; }
    Int coil_hash() const { return static_cast<Int>(reinterpret_cast<std::uintptr_t>(u_.get()) >> 4); }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<MultipartFile> &o) { return !o.is_null() && coil_eq(o.unchecked()); }

private:
    std::shared_ptr<detail::Upload> u_;
};

} // namespace web
} // namespace coil
