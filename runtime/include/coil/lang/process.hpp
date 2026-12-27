// coil.lang: ProcessBuilder and Process (Java's). Included by <coil/runtime.hpp>.
//
// A program is started directly, never through a shell. A Process is a handle:
// copies are the same process. A thread per process waits for its end, so that
// none is left a zombie, and keeps its pipes open while it runs, as a Process
// that is dropped without close() goes on.
#pragma once

#include <coil/io/io.hpp>

#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <optional>
#include <system_error>
#include <thread>

#ifndef _WIN32
#include <csignal>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>
#ifdef __linux__
#include <sys/syscall.h>
#endif
#ifdef __APPLE__
#include <crt_externs.h>
#endif
#endif

namespace coil {
namespace lang {

// ProcessBuilder.Redirect: where a child's output goes.
class ProcessRedirect : public Object {
public:
    static constexpr const char *coil_qualified = "coil.lang.ProcessBuilder.Redirect";
    static Nullable<ProcessRedirect> PIPE, INHERIT, DISCARD;
    enum Kind { Pipe, Inherit, Discard };

    ProcessRedirect() = default;
    explicit ProcessRedirect(Kind kind) : kind_(kind) {}
    Kind coil_kind() const { return kind_; }
    String coil_str() const { return kind_ == Pipe ? "PIPE" : kind_ == Inherit ? "INHERIT" : "DISCARD"; }
    bool coil_eq(const ProcessRedirect &o) const { return kind_ == o.kind_; }
    Int coil_hash() const { return kind_; }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<ProcessRedirect> &o) { return !o.is_null() && coil_eq(o.unchecked()); }

private:
    Kind kind_ = Pipe;
};
inline Nullable<ProcessRedirect> ProcessRedirect::PIPE = ProcessRedirect(ProcessRedirect::Pipe);
inline Nullable<ProcessRedirect> ProcessRedirect::INHERIT = ProcessRedirect(ProcessRedirect::Inherit);
inline Nullable<ProcessRedirect> ProcessRedirect::DISCARD = ProcessRedirect(ProcessRedirect::Discard);

namespace process {

#ifdef _WIN32
using Native = HANDLE;
inline const Native no_handle = nullptr;
inline void close_native(Native h) {
    if (h) CloseHandle(h);
}
#else
using Native = int;
inline constexpr Native no_handle = -1;
inline void close_native(Native fd) {
    if (fd >= 0) ::close(fd);
}
#endif

// Owns a handle until it is released.
struct Owned {
    Native h = no_handle;
    Owned() = default;
    Owned(const Owned &) = delete;
    Owned &operator=(const Owned &) = delete;
    ~Owned() { close_native(h); }
    Native release() {
        Native out = h;
        h = no_handle;
        return out;
    }
};

// Our end of a child's pipe. close() never waits for a thread that is reading
// or writing: the last of them closes the handle then.
class PipeEnd {
public:
    explicit PipeEnd(Native h) : h_(h) {}
    PipeEnd(const PipeEnd &) = delete;
    PipeEnd &operator=(const PipeEnd &) = delete;
    ~PipeEnd() { close_native(h_); }

    void close() {
        std::lock_guard<std::mutex> lk(m_);
        closed_ = true;
        if (users_ == 0) shut();
    }

    class Use {
    public:
        explicit Use(PipeEnd &p) : p_(p) {
            std::lock_guard<std::mutex> lk(p_.m_);
            if (p_.closed_) io::fail("IOException", "Stream closed");
            p_.users_++;
        }
        ~Use() {
            std::lock_guard<std::mutex> lk(p_.m_);
            if (--p_.users_ == 0 && p_.closed_) p_.shut();
        }
        Native get() const { return p_.h_; }

    private:
        PipeEnd &p_;
    };

private:
    void shut() {
        close_native(h_);
        h_ = no_handle;
    }
    std::mutex m_;
    Native h_;
    int users_ = 0;
    bool closed_ = false;
};

struct PipeSource final : io::Source {
    std::shared_ptr<PipeEnd> pipe;
    explicit PipeSource(std::shared_ptr<PipeEnd> p) : pipe(std::move(p)) {}
    std::size_t read(char *buf, std::size_t n) override {
        PipeEnd::Use use(*pipe);
#ifdef _WIN32
        for (;;) {
            DWORD got = 0;
            if (!ReadFile(use.get(), buf, static_cast<DWORD>(std::min<std::size_t>(n, 1 << 30)), &got, nullptr)) {
                if (GetLastError() == ERROR_BROKEN_PIPE) return 0;
                io::fail("IOException", io::detail::error_text(io::detail::last_error()));
            }
            if (got > 0 || n == 0) return got;
        }
#else
        for (;;) {
            auto got = ::read(use.get(), buf, n);
            if (got >= 0) return static_cast<std::size_t>(got);
            if (errno != EINTR) io::fail("IOException", io::detail::error_text(errno));
        }
#endif
    }
    void close() override { pipe->close(); }
};

struct PipeSink final : io::Sink {
    std::shared_ptr<PipeEnd> pipe;
    explicit PipeSink(std::shared_ptr<PipeEnd> p) : pipe(std::move(p)) {}
    void write(const char *buf, std::size_t n) override {
        PipeEnd::Use use(*pipe);
        while (n > 0) {
#ifdef _WIN32
            DWORD put = 0;
            if (!WriteFile(use.get(), buf, static_cast<DWORD>(std::min<std::size_t>(n, 1 << 30)), &put, nullptr)) {
                io::fail("IOException", "Broken pipe");
            }
#else
            auto put = ::write(use.get(), buf, n);
            if (put < 0) {
                if (errno == EINTR) continue;
                io::fail("IOException", errno == EPIPE ? String("Broken pipe") : io::detail::error_text(errno));
            }
#endif
            buf += put;
            n -= static_cast<std::size_t>(put);
        }
    }
    void close() override { pipe->close(); }
};

// What a redirected stream reads: nothing.
struct EmptySource final : io::Source {
    std::size_t read(char *, std::size_t) override { return 0; }
};

// The running program.
struct Child {
    std::mutex m;
    std::condition_variable ended;
    bool exited = false;
    Int code = 0;
    Int pid = 0;
#ifdef _WIN32
    Owned handle;
#endif

    // Ends it, if it hasn't ended: asked to (SIGTERM), or at once. Windows
    // only has the latter.
    void end([[maybe_unused]] bool force) {
        std::lock_guard<std::mutex> lk(m);
        if (exited) return;
#ifdef _WIN32
        TerminateProcess(handle.h, 1);
#else
        ::kill(static_cast<pid_t>(pid), force ? SIGKILL : SIGTERM);
#endif
    }
    bool wait_for(std::chrono::milliseconds most) {
        std::unique_lock<std::mutex> lk(m);
        return ended.wait_for(lk, most, [this] { return exited; });
    }
    void wait() {
        std::unique_lock<std::mutex> lk(m);
        ended.wait(lk, [this] { return exited; });
    }

    // On its own thread. The pid stays ours until `m` is held, so that end()
    // can't signal another process that got it.
    void reap() {
#ifdef _WIN32
        WaitForSingleObject(handle.h, INFINITE);
        std::lock_guard<std::mutex> lk(m);
        DWORD status = 0;
        GetExitCodeProcess(handle.h, &status);
        code = static_cast<std::int32_t>(status);
#else
        siginfo_t info;
        while (::waitid(P_PID, static_cast<id_t>(pid), &info, WEXITED | WNOWAIT) != 0 && errno == EINTR) {
        }
        std::lock_guard<std::mutex> lk(m);
        int status = 0;
        pid_t got;
        while ((got = ::waitpid(static_cast<pid_t>(pid), &status, 0)) < 0 && errno == EINTR) {
        }
        // 128 + the signal's number for one that a signal ended, as in Java.
        code = got < 0 ? -1 : WIFSIGNALED(status) ? 128 + WTERMSIG(status) : WEXITSTATUS(status);
#endif
        exited = true;
        ended.notify_all();
    }
};

// What ProcessBuilder has collected.
struct Spec {
    std::vector<String> command;
    String directory; // "" for this program's
    std::vector<std::pair<String, std::optional<String>>> environment; // changes, in order
    bool clear_environment = false, merge = false;
    ProcessRedirect::Kind out = ProcessRedirect::Pipe, err = ProcessRedirect::Pipe;
};

struct Started {
    std::shared_ptr<Child> child;
    std::shared_ptr<PipeEnd> in, out, err; // out and err: null when redirected
};

[[noreturn]] inline void cannot_run(const Spec &s, const String &why) {
    String where = s.directory.empty() ? String() : " (in directory \"" + s.directory + "\")";
    io::fail("IOException", "Cannot run program \"" + s.command[0] + "\"" + where + ": " + why);
}

#ifdef _WIN32

// An argument as CommandLineToArgvW and the C runtime take it apart again.
inline void quote_argument(std::wstring &line, const std::wstring &arg) {
    if (!arg.empty() && arg.find_first_of(L" \t\n\v\"") == std::wstring::npos) {
        line += arg;
        return;
    }
    line += L'"';
    std::size_t slashes = 0;
    for (wchar_t c : arg) {
        if (c == L'\\') {
            slashes++;
            continue;
        }
        // Backslashes are themselves, except before a quote.
        line.append(c == L'"' ? slashes * 2 + 1 : slashes, L'\\');
        slashes = 0;
        line += c;
    }
    line.append(slashes * 2, L'\\');
    line += L'"';
}

// Windows runs a .bat or .cmd file with cmd.exe, which reads its arguments by
// other rules than these: they could run commands ("BatBadBut").
inline bool is_batch_file(String program) {
    while (!program.empty() && (program.back() == ' ' || program.back() == '.')) program.pop_back();
    program = boot::detail::lower(program);
    std::size_t n = program.size();
    return n >= 4 && (program.compare(n - 4, 4, ".bat") == 0 || program.compare(n - 4, 4, ".cmd") == 0);
}

inline bool same_name(const std::wstring &a, const std::wstring &b) {
    return CompareStringOrdinal(a.c_str(), static_cast<int>(a.size()), b.c_str(), static_cast<int>(b.size()), TRUE) ==
           CSTR_EQUAL;
}

inline std::wstring environment_block(const Spec &s) {
    std::vector<std::pair<std::wstring, std::wstring>> vars; // name, "name=value"
    if (!s.clear_environment) {
        wchar_t *all = GetEnvironmentStringsW();
        for (const wchar_t *p = all; p && *p; p += wcslen(p) + 1) {
            std::wstring entry = p;
            // "=C:=..." entries are the drives' current directories.
            vars.emplace_back(entry.substr(0, entry.find(L'=', 1)), entry);
        }
        if (all) FreeEnvironmentStringsW(all);
    }
    for (const auto &change : s.environment) {
        std::wstring name = boot::files::wide(change.first);
        vars.erase(std::remove_if(vars.begin(), vars.end(), [&](const auto &v) { return same_name(v.first, name); }),
                   vars.end());
        if (change.second) vars.emplace_back(name, name + L"=" + boot::files::wide(*change.second));
    }
    std::stable_sort(vars.begin(), vars.end(), [](const auto &a, const auto &b) {
        return CompareStringOrdinal(a.first.c_str(), -1, b.first.c_str(), -1, TRUE) == CSTR_LESS_THAN;
    });
    std::wstring block;
    for (const auto &v : vars) block += v.second + L'\0';
    if (vars.empty()) block += L'\0';
    return block + L'\0';
}

inline String system_error(const char *call, DWORD e) {
    return String(call) + " error=" + rt::str(Int(e)) + ", " + net::error_string(static_cast<int>(e));
}

// An inheritable handle for the child: NUL, or a copy of one of ours.
inline void child_handle(const Spec &s, Owned &out, DWORD standard) {
    HANDLE mine = standard ? GetStdHandle(standard) : nullptr;
    if (mine && mine != INVALID_HANDLE_VALUE &&
        DuplicateHandle(GetCurrentProcess(), mine, GetCurrentProcess(), &out.h, 0, TRUE, DUPLICATE_SAME_ACCESS)) {
        return;
    }
    SECURITY_ATTRIBUTES inherit{sizeof inherit, nullptr, TRUE};
    out.h = CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &inherit, OPEN_EXISTING,
                        0, nullptr);
    if (out.h == INVALID_HANDLE_VALUE) {
        out.h = nullptr;
        cannot_run(s, system_error("CreateFile", GetLastError()));
    }
}

// A pipe whose `theirs` end the child inherits.
inline void make_pipe(const Spec &s, Owned &ours, Owned &theirs, bool child_reads) {
    Owned read, write;
    if (!CreatePipe(&read.h, &write.h, nullptr, 0)) cannot_run(s, system_error("CreatePipe", GetLastError()));
    theirs.h = child_reads ? read.release() : write.release();
    ours.h = child_reads ? write.release() : read.release();
    SetHandleInformation(theirs.h, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
}

inline Started spawn(const Spec &s) {
    const String &program = s.command[0];
    if (program.find('"') != String::npos || (program.size() > 2 && program.find(':', 2) != String::npos)) {
        cannot_run(s, "invalid character in the program's name");
    }
    if (is_batch_file(program)) {
        cannot_run(s, "batch files are not run: cmd.exe would interpret their arguments as commands");
    }
    std::wstring line = L"\"" + boot::files::wide(program) + L"\"";
    for (std::size_t i = 1; i < s.command.size(); i++) {
        line += L' ';
        quote_argument(line, boot::files::wide(s.command[i]));
    }
    std::wstring environment = environment_block(s), directory = boot::files::wide(s.directory);

    Owned in, out, err, child_in, child_out, child_err;
    make_pipe(s, in, child_in, true);
    if (s.out == ProcessRedirect::Pipe) make_pipe(s, out, child_out, false);
    else child_handle(s, child_out, s.out == ProcessRedirect::Inherit ? STD_OUTPUT_HANDLE : 0);
    if (!s.merge) {
        if (s.err == ProcessRedirect::Pipe) make_pipe(s, err, child_err, false);
        else child_handle(s, child_err, s.err == ProcessRedirect::Inherit ? STD_ERROR_HANDLE : 0);
    }

    // Only these are inherited, not what else is open and inheritable.
    HANDLE inherited[3] = {child_in.h, child_out.h, child_err.h};
    SIZE_T count = s.merge ? 2 : 3, size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
    std::vector<char> space(size);
    auto attributes = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(space.data());
    if (!InitializeProcThreadAttributeList(attributes, 1, 0, &size)) {
        cannot_run(s, system_error("InitializeProcThreadAttributeList", GetLastError()));
    }
    STARTUPINFOEXW start{};
    start.StartupInfo.cb = sizeof start;
    start.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    start.StartupInfo.hStdInput = child_in.h;
    start.StartupInfo.hStdOutput = child_out.h;
    start.StartupInfo.hStdError = s.merge ? child_out.h : child_err.h;
    start.lpAttributeList = attributes;
    PROCESS_INFORMATION info{};
    std::fflush(stdout);
    std::fflush(stderr);
    // No console window for a program that has none of its own to share.
    DWORD flags = CREATE_UNICODE_ENVIRONMENT | EXTENDED_STARTUPINFO_PRESENT | (GetConsoleWindow() ? 0 : CREATE_NO_WINDOW);
    bool ok = UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherited,
                                        count * sizeof(HANDLE), nullptr, nullptr) &&
              CreateProcessW(nullptr, &line[0], nullptr, nullptr, TRUE, flags, &environment[0],
                             directory.empty() ? nullptr : directory.c_str(), &start.StartupInfo, &info);
    DWORD error = ok ? 0 : GetLastError();
    DeleteProcThreadAttributeList(attributes);
    if (!ok) cannot_run(s, system_error("CreateProcess", error));
    CloseHandle(info.hThread);

    Started made;
    made.child = std::make_shared<Child>();
    made.child->handle.h = info.hProcess;
    made.child->pid = static_cast<Int>(info.dwProcessId);
    made.in = std::make_shared<PipeEnd>(in.release());
    if (out.h) made.out = std::make_shared<PipeEnd>(out.release());
    if (err.h) made.err = std::make_shared<PipeEnd>(err.release());
    return made;
}

#else

inline String system_error(int e) { return "error=" + rt::str(Int(e)) + ", " + std::strerror(e); }

// Descriptors 0 to 2 are the child's streams, so ours must be above them.
inline bool move_up(Owned &fd) {
    if (fd.h > 2) return true;
    int moved = ::fcntl(fd.h, F_DUPFD_CLOEXEC, 3);
    if (moved < 0) return false;
    ::close(fd.h);
    fd.h = moved;
    return true;
}

inline void make_pipe(const Spec &s, Owned &read, Owned &write) {
    int fds[2];
#ifdef __linux__
    if (::pipe2(fds, O_CLOEXEC) != 0) cannot_run(s, system_error(errno));
#else
    if (::pipe(fds) != 0) cannot_run(s, system_error(errno));
    ::fcntl(fds[0], F_SETFD, FD_CLOEXEC);
    ::fcntl(fds[1], F_SETFD, FD_CLOEXEC);
#endif
    read.h = fds[0];
    write.h = fds[1];
    if (!move_up(read) || !move_up(write)) cannot_run(s, system_error(errno));
}

inline void discard(const Spec &s, Owned &fd) {
    fd.h = ::open("/dev/null", O_WRONLY | O_CLOEXEC);
    if (fd.h < 0 || !move_up(fd)) cannot_run(s, system_error(errno));
}

// In the child, between fork() and exec: only async-signal-safe calls. Closes
// every descriptor from 3 up but `keep`, whoever opened it.
inline void close_others(int keep, [[maybe_unused]] int limit) {
#if defined(__linux__) && defined(SYS_close_range)
    if ((keep == 3 || ::syscall(SYS_close_range, 3u, static_cast<unsigned>(keep - 1), 0u) == 0) &&
        ::syscall(SYS_close_range, static_cast<unsigned>(keep + 1), ~0u, 0u) == 0) {
        return;
    }
#endif
#ifdef __linux__
    int dir = ::open("/proc/self/fd", O_RDONLY | O_DIRECTORY);
    if (dir >= 0) {
        alignas(8) char entries[1024];
        for (;;) {
            long n = ::syscall(SYS_getdents64, dir, entries, sizeof entries);
            if (n <= 0) break;
            for (long at = 0; at < n;) {
                unsigned short length; // struct linux_dirent64
                std::memcpy(&length, entries + at + 16, sizeof length);
                int fd = 0;
                const char *p = entries + at + 19;
                while (*p >= '0' && *p <= '9') fd = fd * 10 + (*p++ - '0');
                if (!*p && fd > 2 && fd != keep && fd != dir) ::close(fd);
                at += length;
            }
        }
        ::close(dir);
        return;
    }
#endif
    for (int fd = 3; fd < limit; fd++) {
        if (fd != keep) ::close(fd);
    }
}

inline char **own_environment() {
#ifdef __APPLE__
    return *_NSGetEnviron();
#else
    return environ;
#endif
}

// Writing to a child that has gone must fail, not end this program, and
// children must be waited for: what the JVM sets up.
inline void set_up_signals() {
    static const bool done = [] {
        struct sigaction now {};
        if (::sigaction(SIGPIPE, nullptr, &now) == 0 && now.sa_handler == SIG_DFL) std::signal(SIGPIPE, SIG_IGN);
        if (::sigaction(SIGCHLD, nullptr, &now) == 0 && now.sa_handler == SIG_IGN) std::signal(SIGCHLD, SIG_DFL);
        return true;
    }();
    (void)done;
}

inline Started spawn(const Spec &s) {
    set_up_signals();
    const String &program = s.command[0];
    // All that the child needs is made before fork().
    std::vector<String> variables;
    if (!s.clear_environment) {
        for (char **v = own_environment(); v && *v; v++) variables.emplace_back(*v);
    }
    for (const auto &change : s.environment) {
        String prefix = change.first + "=";
        variables.erase(std::remove_if(variables.begin(), variables.end(),
                                       [&](const String &v) { return v.compare(0, prefix.size(), prefix) == 0; }),
                        variables.end());
        if (change.second) variables.push_back(prefix + *change.second);
    }
    // Looked up on this program's PATH, as Java does.
    std::vector<String> paths;
    if (program.find('/') != String::npos || program.empty()) {
        paths.push_back(program);
    } else {
        const char *env = std::getenv("PATH");
        String path = env ? env : "/bin:/usr/bin";
        for (std::size_t i = 0; i <= path.size();) {
            std::size_t colon = std::min(path.find(':', i), path.size());
            String dir = path.substr(i, colon - i);
            paths.push_back((dir.empty() ? String(".") : dir) + "/" + program);
            i = colon + 1;
        }
    }
    std::vector<char *> argv, envp;
    for (const String &a : s.command) argv.push_back(const_cast<char *>(a.c_str()));
    for (const String &v : variables) envp.push_back(const_cast<char *>(v.c_str()));
    argv.push_back(nullptr);
    envp.push_back(nullptr);
    rlimit files{};
    int limit = ::getrlimit(RLIMIT_NOFILE, &files) == 0 && files.rlim_cur < (1 << 20)
                    ? static_cast<int>(files.rlim_cur)
                    : 1 << 20;

    Owned child_in, in, out, child_out, err, child_err, failed, report;
    make_pipe(s, child_in, in);
    if (s.out == ProcessRedirect::Pipe) make_pipe(s, out, child_out);
    else if (s.out == ProcessRedirect::Discard) discard(s, child_out);
    if (!s.merge) {
        if (s.err == ProcessRedirect::Pipe) make_pipe(s, err, child_err);
        else if (s.err == ProcessRedirect::Discard) discard(s, child_err);
    }
    make_pipe(s, failed, report); // closed by a successful exec
    std::fflush(stdout);
    std::fflush(stderr);

    pid_t pid = ::fork();
    if (pid < 0) cannot_run(s, system_error(errno));
    if (pid == 0) {
        int error = 0;
        if (::dup2(child_in.h, 0) < 0 || (child_out.h >= 0 && ::dup2(child_out.h, 1) < 0) ||
            (s.merge ? ::dup2(1, 2) < 0 : child_err.h >= 0 && ::dup2(child_err.h, 2) < 0) ||
            (!s.directory.empty() && ::chdir(s.directory.c_str()) != 0)) {
            error = errno;
        } else {
            close_others(report.h, limit);
            struct sigaction usual {};
            usual.sa_handler = SIG_DFL;
            ::sigaction(SIGPIPE, &usual, nullptr);
            // A coil.boot application blocks SIGINT and SIGTERM in its threads.
            sigset_t none;
            sigemptyset(&none);
            ::sigprocmask(SIG_SETMASK, &none, nullptr);
            bool denied = false;
            for (const String &path : paths) {
                ::execve(path.c_str(), argv.data(), envp.data());
                error = errno;
                denied = denied || error == EACCES;
                if (error != ENOENT && error != ENOTDIR && error != EACCES) break;
            }
            if (denied && (error == ENOENT || error == ENOTDIR)) error = EACCES;
        }
        [[maybe_unused]] auto n = ::write(report.h, &error, sizeof error);
        ::_exit(127);
    }
    close_native(report.release());
    int error = 0;
    ssize_t got;
    while ((got = ::read(failed.h, &error, sizeof error)) < 0 && errno == EINTR) {
    }
    if (got > 0) {
        while (::waitpid(pid, nullptr, 0) < 0 && errno == EINTR) {
        }
        cannot_run(s, system_error(error));
    }

    Started made;
    made.child = std::make_shared<Child>();
    made.child->pid = pid;
    made.in = std::make_shared<PipeEnd>(in.release());
    if (out.h >= 0) made.out = std::make_shared<PipeEnd>(out.release());
    if (err.h >= 0) made.err = std::make_shared<PipeEnd>(err.release());
    return made;
}

#endif

inline Started start(const Spec &s) {
    Started made = spawn(s);
    try {
        std::thread([made] { made.child->reap(); }).detach();
    } catch (const std::system_error &e) {
        made.child->end(true);
        made.child->reap();
        cannot_run(s, e.what());
    }
    return made;
}

} // namespace process

class Process : public io::Handle {
public:
    static constexpr bool coil_handle = true;
    static constexpr const char *coil_qualified = "coil.lang.Process";
    Process() = default;
    explicit Process(const process::Started &made) : Handle(std::make_shared<State>(made)) {}

    Nullable<io::OutputStream> getOutputStream() const { return state().output; }
    Nullable<io::InputStream> getInputStream() const { return state().input; }
    Nullable<io::InputStream> getErrorStream() const { return state().error; }
    Nullable<io::BufferedReader> inputReader() { return reader(state().input_reader, state().input); }
    Nullable<io::BufferedReader> errorReader() { return reader(state().error_reader, state().error); }

    Nullable<Int> waitFor() {
        process::Child &c = child();
        c.wait();
        return exitValue();
    }
    Nullable<Boolean> waitFor(const Nullable<util::Duration> &timeout) {
        util::Duration d = rt::need(timeout, "waitFor() duration is null");
        Int ms = d.isNegative().get("isNegative()") ? 0
                 : d.getSeconds().get("getSeconds()") > 1000000000 ? Int(1000000000000)
                                                                   : d.toMillis().get("toMillis()");
        return child().wait_for(std::chrono::milliseconds(ms));
    }
    Nullable<Int> exitValue() const {
        process::Child &c = child();
        std::lock_guard<std::mutex> lk(c.m);
        if (!c.exited) throw Panic("IllegalThreadStateException: process has not exited");
        return c.code;
    }
    Nullable<Boolean> isAlive() const {
        process::Child &c = child();
        std::lock_guard<std::mutex> lk(c.m);
        return !c.exited;
    }
    Nullable<Int> pid() const { return child().pid; }
    void destroy() { child().end(false); }
    Nullable<Process> destroyForcibly() {
        child().end(true);
        return *this;
    }

    // Ends a process that is still running: asks it to, and kills it if it has
    // not ended two seconds later. It has ended when this returns.
    void close() override {
        std::lock_guard<std::recursive_mutex> lk(state_->m);
        if (state_->closed) return;
        state_->closed = true;
        State &s = state();
        process::Child &c = child();
        c.end(false);
        // Also before waiting: one that writes what nobody reads can't end.
        s.made.in->close();
        if (s.made.out) s.made.out->close();
        if (s.made.err) s.made.err->close();
        if (!c.wait_for(std::chrono::seconds(2))) {
            c.end(true);
            c.wait();
        }
    }

    String coil_str() override {
        process::Child &c = child();
        std::lock_guard<std::mutex> lk(c.m);
        return "Process[pid=" + rt::str(c.pid) + ", exitValue=" + (c.exited ? rt::str(c.code) : String("\"not exited\"")) + "]";
    }
    Process *coil_clone() const override { return new Process(*this); }
    const char *coil_class_name() const override { return coil_qualified; }
    bool coil_eq(const Process &o) const { return state_ == o.state_; }
    Nullable<Boolean> equals(const Nullable<Process> &o) { return !o.is_null() && coil_eq(o.unchecked()); }

private:
    struct State : io::HandleState {
        process::Started made;
        io::OutputStream output;
        io::InputStream input, error;
        Nullable<io::BufferedReader> input_reader, error_reader;
        static io::InputStream stream(const std::shared_ptr<process::PipeEnd> &p) {
            if (!p) return io::InputStream(std::make_shared<process::EmptySource>());
            return io::InputStream(std::make_shared<process::PipeSource>(p));
        }
        explicit State(const process::Started &m)
            : made(m), output(std::make_shared<process::PipeSink>(m.in)), input(stream(m.out)), error(stream(m.err)) {}
    };
    State &state() const { return static_cast<State &>(*state_); }
    process::Child &child() const { return *state().made.child; }
    // One reader for a stream, as it holds what it has read ahead.
    Nullable<io::BufferedReader> reader(Nullable<io::BufferedReader> &kept, const io::InputStream &in) {
        std::lock_guard<std::recursive_mutex> lk(state_->m);
        if (kept.is_null()) kept = io::BufferedReader(Nullable<io::InputStream>(in));
        return kept;
    }
};

// java.lang.ProcessBuilder: a value. Its setters change it, and return a copy
// of it to chain on.
class ProcessBuilder : public Object {
public:
    static constexpr const char *coil_qualified = "coil.lang.ProcessBuilder";
    ProcessBuilder() = default;
    explicit ProcessBuilder(const Nullable<util::List<String>> &command) { set_command(command); }

    Nullable<ProcessBuilder> command(const Nullable<util::List<String>> &command) {
        set_command(command);
        return *this;
    }
    Nullable<util::List<String>> command() const {
        util::List<String> out;
        for (const String &a : spec_.command) out.add(Nullable<String>(a));
        return out;
    }
    Nullable<ProcessBuilder> directory(const Nullable<io::Path> &dir) {
        spec_.directory = dir.is_null() ? String() : dir.unchecked().coil_text();
        return *this;
    }
    Nullable<io::Path> directory() const {
        if (spec_.directory.empty()) return {};
        return io::Path(spec_.directory);
    }
    Nullable<ProcessBuilder> putEnvironment(const Nullable<String> &name, const Nullable<String> &value) {
        spec_.environment.emplace_back(variable(name), rt::need(value, "environment variable value is null"));
        return *this;
    }
    Nullable<ProcessBuilder> removeEnvironment(const Nullable<String> &name) {
        spec_.environment.emplace_back(variable(name), std::nullopt);
        return *this;
    }
    Nullable<ProcessBuilder> clearEnvironment() {
        spec_.environment.clear();
        spec_.clear_environment = true;
        return *this;
    }
    Nullable<ProcessBuilder> redirectErrorStream(const Nullable<Boolean> &merge) {
        spec_.merge = rt::need(merge, "redirectErrorStream() argument is null");
        return *this;
    }
    Nullable<Boolean> redirectErrorStream() const { return spec_.merge; }
    Nullable<ProcessBuilder> redirectOutput(const Nullable<ProcessRedirect> &to) {
        spec_.out = rt::need(to, "redirectOutput() argument is null").coil_kind();
        return *this;
    }
    Nullable<ProcessBuilder> redirectError(const Nullable<ProcessRedirect> &to) {
        spec_.err = rt::need(to, "redirectError() argument is null").coil_kind();
        return *this;
    }
    Nullable<Process> start() const {
        if (spec_.command.empty()) throw Panic("IndexOutOfBoundsException: the command is empty");
        for (const String &a : spec_.command) {
            if (a.find('\0') != String::npos) process::cannot_run(spec_, "invalid null character in command");
        }
        if (spec_.directory.find('\0') != String::npos) process::cannot_run(spec_, "invalid null character in directory");
        return Process(process::start(spec_));
    }

    String coil_str() const { return String(coil_qualified) + "@" + rt::hex(coil_hash()); }
    bool coil_eq(const ProcessBuilder &o) const { return this == &o; }
    Int coil_hash() const { return static_cast<Int>(static_cast<std::uint32_t>(identity() * 0x9E3779B9u)); }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<ProcessBuilder> &o) { return !o.is_null() && coil_eq(o.unchecked()); }

private:
    void set_command(const Nullable<util::List<String>> &command) {
        std::vector<String> out;
        for (const auto &a : rt::need(command, "command is null").coil_items()) {
            out.push_back(rt::need(a, "command has a null element"));
        }
        spec_.command = std::move(out);
    }
    static String variable(const Nullable<String> &name) {
        const String &n = rt::need(name, "environment variable name is null");
        if (n.empty() || n.find('=', 1) != String::npos || n.find('\0') != String::npos) {
            throw Panic("IllegalArgumentException: Invalid environment variable name: \"" + n + "\"");
        }
        return n;
    }

    process::Spec spec_;
};

} // namespace lang
} // namespace coil
