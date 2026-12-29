// The platform layer of coil.ipc: where the sockets are, and how one is
// listened on and connected to. Linux, macOS and Windows 10 1803 or later.
#pragma once

#include <coil/boot/boot.hpp>

#include <cstddef>
#include <cstdlib>
#include <memory>
#include <utility>

#ifndef _WIN32
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/un.h>
#endif

namespace coil {
namespace ipc {
namespace detail {

#ifdef _WIN32
// <afunix.h>'s sockaddr_un, which not every toolchain has.
struct Address {
    unsigned short sun_family;
    char sun_path[108];
};
inline const char separator = '\\';
#else
using Address = sockaddr_un;
inline const char separator = '/';
#endif

inline net::IoError failed(const String &what, int err) { return net::IoError(what + ": " + net::error_string(err)); }

#ifdef _WIN32

inline std::wstring wide(const String &s) {
    int n = ::MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring out(static_cast<std::size_t>(n), L'\0');
    if (n) ::MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), &out[0], n);
    return out;
}

inline String narrow(const wchar_t *s) {
    int n = ::WideCharToMultiByte(CP_UTF8, 0, s, -1, nullptr, 0, nullptr, nullptr);
    if (n <= 1) return String();
    String out(static_cast<std::size_t>(n), '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, s, -1, &out[0], n, nullptr, nullptr);
    out.resize(static_cast<std::size_t>(n) - 1);
    return out;
}

// The folder is as private as where it is: %TEMP% is its user's own.
inline void private_dir(const String &path) {
    const std::wstring w = wide(path);
    if (!::CreateDirectoryW(w.c_str(), nullptr) && ::GetLastError() != ERROR_ALREADY_EXISTS) {
        throw net::IoError("cannot create the IPC folder '" + path + "'");
    }
    const DWORD attributes = ::GetFileAttributesW(w.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_DIRECTORY)) {
        throw net::IoError("the IPC folder '" + path + "' is not a folder");
    }
}

inline String directory() {
    if (const wchar_t *given = ::_wgetenv(L"COIL_IPC_DIR")) {
        if (*given) {
            const String dir = narrow(given);
            private_dir(dir);
            return dir;
        }
    }
    wchar_t temp[MAX_PATH + 1];
    const DWORD n = ::GetTempPathW(MAX_PATH + 1, temp);
    if (n == 0 || n > MAX_PATH) throw net::IoError("there is no temporary folder for IPC");
    const String root = narrow(temp) + "coil-ipc"; // GetTempPathW ends with '\'
    private_dir(root);
    const String dir = root + separator + String(boot::app_info().name);
    private_dir(dir);
    return dir;
}

#else

// Refuses a folder that another user could have made or can look into: in
// /tmp, one could pose as a service there.
inline void private_dir(const String &path) {
    if (::mkdir(path.c_str(), 0700) != 0 && errno != EEXIST) throw failed("cannot create the IPC folder '" + path + "'", errno);
    struct stat st{};
    if (::lstat(path.c_str(), &st) != 0) throw failed("cannot read the IPC folder '" + path + "'", errno);
    if (!S_ISDIR(st.st_mode) || st.st_uid != ::geteuid() || (st.st_mode & 077) != 0) {
        throw net::IoError("the IPC folder '" + path + "' must be a folder that only its owner, this user, can open");
    }
}

inline String directory() {
    const char *given = std::getenv("COIL_IPC_DIR");
    if (given && *given) {
        private_dir(given);
        return given;
    }
    const char *runtime = std::getenv("XDG_RUNTIME_DIR");
    const String root = runtime && *runtime ? String(runtime) + "/coil-ipc"
                                            : "/tmp/coil-ipc-" + std::to_string(static_cast<unsigned long>(::geteuid()));
    private_dir(root);
    const String dir = root + separator + String(boot::app_info().name);
    private_dir(dir);
    return dir;
}

#endif

inline Address address(const String &path) {
    Address a{};
    a.sun_family = AF_UNIX;
    if (path.size() >= sizeof a.sun_path) {
        throw net::IoError("the socket path is too long: '" + path + "'; set COIL_IPC_DIR to a shorter folder");
    }
    std::memcpy(a.sun_path, path.data(), path.size());
    return a;
}

// What a listening service holds. Only the holder of the lock may replace the
// socket file, so one left by a process that died is safe to remove.
class Held {
public:
    explicit Held(const String &path) : path_(path) {
        const String lock = path + ".lock";
#ifdef _WIN32
        lock_ = ::CreateFileW(wide(lock).c_str(), GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (lock_ == INVALID_HANDLE_VALUE) throw net::IoError("another process is already listening (" + lock + ")");
#else
        lock_ = ::open(lock.c_str(), O_CREAT | O_WRONLY | O_CLOEXEC, 0600);
        if (lock_ < 0) throw failed("cannot open '" + lock + "'", errno);
        if (::flock(lock_, LOCK_EX | LOCK_NB) != 0) {
            ::close(lock_);
            throw net::IoError("another process is already listening (" + lock + ")");
        }
#endif
        remove();
    }
    ~Held() {
        remove();
#ifdef _WIN32
        ::CloseHandle(lock_);
#else
        ::close(lock_); // the file stays: removing it would race with the next holder
#endif
    }
    Held(const Held &) = delete;
    Held &operator=(const Held &) = delete;

private:
    void remove() {
#ifdef _WIN32
        ::DeleteFileW(wide(path_).c_str());
#else
        ::unlink(path_.c_str());
#endif
    }
    String path_;
#ifdef _WIN32
    HANDLE lock_;
#else
    int lock_;
#endif
};

inline String socket_path(const String &dir, const String &service) { return dir + separator + service + ".sock"; }

// A listening socket, and what to keep for as long as it is open.
inline std::pair<net::socket_t, std::shared_ptr<void>> listen(const String &service) {
    net::init();
    const String path = socket_path(directory(), service);
    const Address a = address(path);
    auto held = std::make_shared<Held>(path);
    const net::socket_t s = net::tcp_socket(AF_UNIX); // a stream socket, of any family
    if (s == net::invalid) throw failed("could not create a socket", net::last_error());
    if (::bind(s, reinterpret_cast<const sockaddr *>(&a), sizeof a) != 0 || ::listen(s, 128) != 0) {
        const int err = net::last_error();
        net::close(s);
        throw failed("could not listen on '" + path + "'", err);
    }
    return {s, held};
}

inline net::Stream connect(const std::string &service, int) {
    net::init();
    const String path = socket_path(directory(), service);
    const Address a = address(path);
    const net::socket_t s = net::tcp_socket(AF_UNIX);
    if (s == net::invalid) throw failed("could not create a socket", net::last_error());
    // A local connect answers at once: there is no time limit to set.
    if (::connect(s, reinterpret_cast<const sockaddr *>(&a), sizeof a) != 0) {
        const int err = net::last_error();
        net::close(s);
        throw failed("no service is listening at ipc://" + service, err);
    }
    return net::Stream(s);
}

} // namespace detail
} // namespace ipc
} // namespace coil
