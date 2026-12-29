// coil.boot: CoilApplication, ApplicationContext, Environment (Spring Boot's
// SpringApplication, ApplicationContext and Environment).
// Included at the end of <coil/runtime.hpp>.
//
// CoilApplication.run(X.class, args) creates the beans of X's context (X and
// the components it scans), injects their @Value and @Autowired fields, calls
// their @PostConstruct methods, starts a web server if the context has
// controllers, and returns without blocking. When main returns, open
// applications are closed newest first (calling @PreDestroy), unless one has
// coil.main.keep-alive, @Scheduled methods or a running web server: then the process runs until
// SIGINT/SIGTERM, which close every application and exit 128 + signal.
//
// Properties, highest precedence first: --key=value arguments given to run,
// the environment (relaxed names: SERVER_PORT for server.port), the
// application-<profile>.toml and application.toml files found when run is
// called, and those compiled in by coil (see load_config()). Values may hold
// ${key}, ${key:default} and ${env.NAME} placeholders.
#pragma once

#include <coil/runtime.hpp>
#include <coil/boot/config.hpp>
#include <coil/boot/scheduling.hpp>

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <typeindex>
#include <map>
#include <memory>
#include <mutex>
#include <thread>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <process.h>
#include <windows.h>
#else
#include <pthread.h>
#include <signal.h>
#include <unistd.h>
#endif

namespace coil {
namespace boot {

class Context;

namespace detail {

// A bean definition of one context: created once, on first need. `type` is
// how it is stored: its class, or the return type of its @Bean method.
struct BeanDef {
    String name, qualified;
    std::type_index type;
    std::function<std::shared_ptr<void>(Context &, BeanDef &)> create;
    std::shared_ptr<void> instance; // a shared_ptr<Nullable<T>>
    bool creating = false;
    bool primary = false; // @Primary
    // Hierarchy objects: the bean as a Poly, for getBean() by a supertype.
    const Poly *(*poly)(const std::shared_ptr<void> &) = nullptr;
    std::map<std::type_index, std::shared_ptr<void>> aliases; // getBean() by a supertype: Nullable<Super>
};

template <class B>
auto poly_of() -> const Poly *(*)(const std::shared_ptr<void> &) {
    if constexpr (std::is_base_of_v<Poly, B>) {
        return [](const std::shared_ptr<void> &p) -> const Poly * {
            const Nullable<B> &n = *static_cast<const Nullable<B> *>(p.get());
            return n.is_null() ? nullptr : static_cast<const Poly *>(&n.unchecked());
        };
    } else {
        return nullptr;
    }
}

// A failure to inject a dependency, already described: not the constructor's.
struct InjectionError : Panic {
    explicit InjectionError(const Panic &p) : Panic(p) {}
};

inline const std::chrono::steady_clock::time_point process_start = std::chrono::steady_clock::now();

// Spring's SystemEnvironmentPropertySource: "server.port" is found as
// server.port, server_port, SERVER.PORT or SERVER_PORT; "a.b[0]" as A_B_0;
// "max-size" as MAXSIZE or MAX_SIZE.
inline bool env_lookup(const String &key, String &out) {
    String relaxed, dashes;
    for (char c : key) {
        if (c == ']') continue;
        bool part = c == '.' || c == '[';
        if (c != '-') relaxed += part ? '_' : c;
        dashes += part || c == '-' ? '_' : c;
    }
    const String names[5] = {key, relaxed, upper(key), upper(relaxed), upper(dashes)};
    for (const String &n : names) {
        if (const char *v = std::getenv(n.c_str())) {
            out = v;
            return true;
        }
    }
    return false;
}

// One application context.
struct State : std::enable_shared_from_this<State> {
    const AppInfo *info = nullptr;
    String qualified, simple, bean_name, id;
    std::vector<std::pair<String, String>> args; // --key=value, in first-seen order
    std::vector<std::pair<String, String>> test_props; // a test's own settings
    std::map<String, std::function<std::shared_ptr<void>()>> replaced; // a test's mocks, by the name of their bean
    std::vector<Source> sources;                 // files, highest precedence first: see load_config()
    std::vector<String> profiles, default_profiles;    // the active ones
    std::atomic<bool> active{false};
    bool keep_alive = false;
    bool holds_process = false; // counted in keep_alive_open: keep-alive, a web server or @Scheduled
    Int startup_date = 0;
    std::uint64_t number = 0;
    std::deque<BeanDef> beans;                     // in registration order
    std::mutex aliases;                            // guards BeanDef::aliases
    std::vector<std::function<void()>> destroys;   // in creation order
    std::vector<web::Route> routes;
    std::shared_ptr<const web::cors::Mappings> cors; // WebMvcConfigurer.addCorsMappings
    web::ErrorHandling errors;    // @RestControllerAdvice, server.error.*
    web::Server::Handler handler; // set by coil.security: wraps dispatch()
    std::unique_ptr<web::Server> server;
    // Instead of a TCP port (coil.ipc): how the server listens, and where.
    std::function<void(web::Server &)> listener;
    String listener_url;
    std::shared_ptr<Scheduler> scheduler = std::make_shared<Scheduler>();
    // @Async: a TaskExecutor, made when first injected (see boot/tasks.hpp).
    mutable std::shared_ptr<void> executor;
    mutable std::function<void()> stop_executor;
    std::vector<std::pair<String, String>> server_props; // local.server.port
    std::shared_ptr<void> database; // a data::Database, see boot/database.hpp
    std::function<void()> close_database;

    // A raw value from the property sources.
    bool source(const String &key, String &out) const {
        for (const auto &a : server_props) {
            if (a.first == key) {
                out = a.second;
                return true;
            }
        }
        if (outside(key, out)) return true;
        for (const Source &s : sources) {
            if (const String *v = s.find(key)) {
                out = *v;
                return true;
            }
        }
        return false;
    }
    // From the arguments or the environment.
    bool outside(const String &key, String &out) const {
        for (const auto *given : {&test_props, &args}) {
            for (const auto &a : *given) {
                if (a.first == key) {
                    out = a.second;
                    return true;
                }
            }
        }
        return env_lookup(key, out);
    }
    // Every key that is set, but for those in the environment.
    std::vector<String> keys() const {
        std::vector<String> out;
        for (const auto *given : {&test_props, &args}) {
            for (const auto &a : *given) out.push_back(a.first);
        }
        for (const Source &s : sources) {
            for (const auto &p : s.props) out.push_back(p.first);
        }
        return out;
    }

    // Does a profile expression (@Profile) match? Without active profiles,
    // the default ones count.
    bool accepts(const String &expression) const {
        auto active_one = [](const void *ctx, const char *name, std::size_t length) {
            const State &s = *static_cast<const State *>(ctx);
            const std::vector<String> &on = s.profiles.empty() ? s.default_profiles : s.profiles;
            return std::find(on.begin(), on.end(), String(name, length)) != on.end();
        };
        int r = coil_profile_matches(expression.c_str(), active_one, this);
        if (r < 0) throw fail("IllegalArgumentException", "Malformed profile expression [" + expression + "]");
        return r == 1;
    }

    // A placeholder's key: a property, else ${env.NAME} reads variable NAME.
    bool lookup(const String &key, String &out) const {
        if (source(key, out)) return true;
        if (key.compare(0, 4, "env.") == 0 && key.size() > 4) {
            if (const char *v = std::getenv(key.c_str() + 4)) {
                out = v;
                return true;
            }
        }
        return false;
    }

    // Spring's PropertyPlaceholderHelper. Strict: an unresolvable placeholder
    // throws; otherwise it is kept as written.
    String resolve(const String &text, bool strict, std::vector<String> &visiting) const {
        String out;
        std::size_t i = 0;
        while (i < text.size()) {
            std::size_t start = text.find("${", i);
            if (start == String::npos) {
                out.append(text, i, String::npos);
                break;
            }
            out.append(text, i, start - i);
            std::size_t depth = 1, j = start + 2;
            for (; j < text.size(); j++) {
                if (text.compare(j, 2, "${") == 0) {
                    depth++;
                    j++;
                } else if (text[j] == '}' && --depth == 0) {
                    break;
                }
            }
            if (j >= text.size()) { // no closing brace: literal text
                out.append(text, start, String::npos);
                break;
            }
            String inner = resolve(text.substr(start + 2, j - start - 2), strict, visiting);
            String key = inner, def;
            std::size_t colon = inner.find(':');
            bool has_def = colon != String::npos;
            if (has_def) {
                key = inner.substr(0, colon);
                def = inner.substr(colon + 1);
            }
            if (std::find(visiting.begin(), visiting.end(), key) != visiting.end()) {
                throw fail("IllegalArgumentException",
                           "Circular placeholder reference '" + key + "' in property definitions");
            }
            String val;
            if (lookup(key, val)) {
                visiting.push_back(key);
                out += resolve(val, strict, visiting);
                visiting.pop_back();
            } else if (has_def) {
                out += def;
            } else if (strict) {
                throw fail("IllegalArgumentException",
                           "Could not resolve placeholder '" + key + "' in value \"" + text + "\"");
            } else {
                out.append(text, start, j - start + 1);
            }
            i = j + 1;
        }
        return out;
    }

    Nullable<String> property(const String &key) const {
        String v;
        if (!lookup(key, v)) return null;
        std::vector<String> visiting{key};
        return resolve(v, true, visiting);
    }

    String property_or(const String &key, const String &def) const {
        Nullable<String> v = property(key);
        return v.is_null() ? def : v.unchecked();
    }
};

// ---- Configuration files --------------------------------------------------------
// As Spring Boot orders them, lowest first: application.toml compiled in, its
// profiles' files, ./application.toml and ./config/application.toml, and their
// profiles' files. coil.config.location names other places instead;
// coil.config.additional-location names more, which come after these.

struct ConfigPlace {
    bool packaged = false;
    std::vector<String> files; // "config/application.toml": a later one wins
    std::vector<bool> optional;
};

inline ConfigPlace config_place(const String &location) {
    ConfigPlace place;
    for (String path : split_list(location, ';')) {
        bool optional = path.compare(0, 9, "optional:") == 0;
        if (optional) path = path.substr(9);
        if (path.compare(0, 10, "classpath:") == 0) { // Spring's name for what is in the program
            place.packaged = true;
            continue;
        }
        if (path.compare(0, 5, "file:") == 0) path = path.substr(5);
        if (path.empty()) continue;
        bool dir = path.back() == '/' || path.back() == '\\' || is_directory(path);
        if (dir && !optional && !is_directory(path)) {
            throw fail("ConfigDataLocationNotFoundException", "Config data location '" + path + "' cannot be found");
        }
        if (dir) path += path.back() == '/' || path.back() == '\\' ? "application.toml" : "/application.toml";
        place.files.push_back(path);
        place.optional.push_back(optional || dir);
    }
    return place;
}

// "a/application.toml" -> "a/application-dev.toml"
inline String profile_file(const String &path, const String &profile) {
    std::size_t slash = path.find_last_of("/\\"), dot = path.rfind('.');
    if (dot == String::npos || (slash != String::npos && dot < slash)) dot = path.size();
    return path.substr(0, dot) + "-" + profile + path.substr(dot);
}

// The files of one place, highest precedence first; `profile` is "" for those
// of no profile.
inline void read_place(const State &s, const ConfigPlace &place, const String &profile, std::vector<Source> &out) {
    for (std::size_t i = place.files.size(); i-- > 0;) {
        String path = profile.empty() ? place.files[i] : profile_file(place.files[i], profile);
        if (!read_config(path, profile, out) && profile.empty() && !place.optional[i]) {
            throw fail("ConfigDataResourceNotFoundException", "Config data resource 'file [" + path + "]' does not exist");
        }
    }
    if (!place.packaged) return;
    const std::vector<Property> *props = profile.empty() ? &s.info->props : nullptr;
    for (const ProfileProperties &p : s.info->profiles) {
        if (profile == p.profile) props = &p.props;
    }
    if (!props) return;
    Source source{"the program's application" + (profile.empty() ? String() : "-" + profile) + ".toml", profile, {}};
    for (const Property &p : *props) source.props.emplace_back(p.key, p.value);
    out.push_back(std::move(source));
}

inline void add_profile(const State &s, const String &name, std::vector<String> &out) {
    if (!coil_profile_name(name.c_str())) {
        throw fail("IllegalStateException", "Invalid profile '" + name + "': must contain only letters, digits, '-', '_', "
                                            "'.', '+' or '@'");
    }
    if (std::find(out.begin(), out.end(), name) != out.end()) return;
    out.push_back(name);
    for (const String &member : split_list(s.property_or("coil.profiles.group." + name, ""), ',')) add_profile(s, member, out);
}

// Reads the files, and finds which profiles are active.
inline void load_config(State &s) {
    auto outside = [&s](const char *key, const String &def) {
        String v;
        return s.outside(key, v) ? v : def;
    };
    String locations = outside("coil.config.location", "classpath:/,optional:./;optional:config/");
    std::vector<ConfigPlace> places;
    for (const String &l : split_list(locations + "," + outside("coil.config.additional-location", ""), ',')) {
        places.push_back(config_place(l));
    }
    // The name and version are the project's, wherever the settings are.
    Source name{"the program", "", {}};
    for (const Property &p : s.info->props) {
        if (std::strncmp(p.key, "coil.application.", 17) == 0) name.props.emplace_back(p.key, p.value);
    }
    std::vector<Source> plain;
    for (std::size_t i = places.size(); i-- > 0;) read_place(s, places[i], "", plain);
    plain.push_back(name);

    s.sources = plain;
    s.profiles.clear();
    s.default_profiles.clear();
    for (const String &p : split_list(s.property_or("coil.profiles.active", ""), ',')) add_profile(s, p, s.profiles);
    for (const String &p : split_list(s.property_or("coil.profiles.include", ""), ',')) add_profile(s, p, s.profiles);
    for (const String &p : split_list(s.property_or("coil.profiles.default", "default"), ',')) {
        add_profile(s, p, s.default_profiles);
    }

    const std::vector<String> &on = s.profiles.empty() ? s.default_profiles : s.profiles;
    std::vector<Source> files;
    for (std::size_t i = places.size(); i-- > 0;) {
        for (std::size_t k = on.size(); k-- > 0;) read_place(s, places[i], on[k], files); // the last profile wins
    }
    for (const Source &f : files) {
        for (const auto &p : f.props) {
            if (p.first.compare(0, 14, "coil.profiles.") != 0) continue;
            throw fail("InactiveConfigDataAccessException", "Property '" + p.first + "' in " + f.origin +
                                                                " is invalid in a profile's file: it belongs in application.toml");
        }
    }
    files.insert(files.end(), plain.begin(), plain.end());
    s.sources = std::move(files);
}

// ---- Registry and shutdown ----------------------------------------------------

struct Registry {
    std::recursive_mutex lifecycle; // starting and closing applications
    std::mutex wait_m;              // with cv: main waiting for keep-alive contexts
    std::condition_variable cv;
    std::vector<std::shared_ptr<State>> contexts; // in start order
    std::atomic<int> keep_alive_open{0};
    std::atomic<int> signal{0};
    bool installed = false;
    std::uint64_t next = 0;
};

// Never destroyed: the signal thread may use it while the process exits.
inline Registry &registry() {
    static Registry *r = new Registry;
    return *r;
}

inline void wake() {
    Registry &r = registry();
    { std::lock_guard<std::mutex> lk(r.wait_m); }
    r.cv.notify_all();
}

// Timers and @Async tasks end before the components that they use are destroyed.
inline void stop_tasks(State &s) {
    s.scheduler->stop();
    if (s.stop_executor) s.stop_executor();
}

// @PreDestroy, in reverse creation order: dependents before their dependencies.
inline void destroy_beans(State &s) {
    std::vector<std::function<void()>> d = std::move(s.destroys);
    s.destroys.clear();
    for (auto it = d.rbegin(); it != d.rend(); ++it) (*it)();
}

inline void close(State &s) {
    Registry &r = registry();
    if (!s.active) return; // also by a request, while the thread that closes waits for it
    std::lock_guard<std::recursive_mutex> lk(r.lifecycle);
    if (!s.active.exchange(false)) return;
    if (s.holds_process) r.keep_alive_open--;
    if (s.server) s.server->stop();
    stop_tasks(s);
    destroy_beans(s);
    if (s.close_database) s.close_database();
    wake();
}

// Newest first, like Spring's shutdown hooks closing contexts.
inline void close_all() {
    Registry &r = registry();
    std::lock_guard<std::recursive_mutex> lk(r.lifecycle);
    std::vector<std::shared_ptr<State>> all = r.contexts;
    for (auto it = all.rbegin(); it != all.rend(); ++it) close(**it);
}

inline long process_id() {
#ifdef _WIN32
    return _getpid();
#else
    return getpid();
#endif
}

inline void exit_on_signal(int sig) {
    close_all();
    std::fflush(stdout);
    std::fflush(stderr);
    std::_Exit(128 + sig);
}

// rt::after_main: wait while keep-alive applications run, then close all.
inline int after_main(int code) {
    Registry &r = registry();
    {
        std::unique_lock<std::mutex> lk(r.wait_m);
        r.cv.wait(lk, [&r] { return r.keep_alive_open.load() == 0 || r.signal.load() != 0; });
    }
    if (int sig = r.signal.load()) exit_on_signal(sig);
    close_all();
    return code;
}

#ifdef _WIN32
inline BOOL WINAPI on_console_event(DWORD type) {
    int sig = type == CTRL_C_EVENT ? 2 : 15; // SIGINT : SIGTERM
    registry().signal = sig;
    wake();
    exit_on_signal(sig);
    return TRUE;
}
#endif

// On the first run(): SIGINT/SIGTERM go to a thread that closes the
// applications (the JVM's shutdown hooks), and main's end closes them too.
inline void install() {
    Registry &r = registry();
    if (r.installed) return;
    r.installed = true;
    rt::after_main() = &after_main;
#ifdef _WIN32
    // Ctrl+C / Ctrl+Break / console close arrive on a thread Windows creates.
    ::SetConsoleCtrlHandler(&on_console_event, TRUE);
#else
    sigset_t set;
    sigemptyset(&set);
    sigaddset(&set, SIGINT);
    sigaddset(&set, SIGTERM);
    pthread_sigmask(SIG_BLOCK, &set, nullptr);
    std::thread([set] {
        int sig = 0;
        while (sigwait(&set, &sig) != 0) {
        }
        registry().signal = sig;
        wake();
        exit_on_signal(sig);
    }).detach();
#endif
}

// ---- Lifecycle callbacks (called by generated code) ---------------------------

inline String decapitalize(const String &s) { // java.beans.Introspector
    if (s.empty() || (s.size() > 1 && s[0] >= 'A' && s[0] <= 'Z' && s[1] >= 'A' && s[1] <= 'Z')) return s;
    String r = s;
    if (r[0] >= 'A' && r[0] <= 'Z') r[0] = static_cast<char>(r[0] - 'A' + 'a');
    return r;
}

inline const Logger &boot_log() {
    static const Logger log("coil.boot.CoilApplication");
    return log;
}

// Spring's SimpleCommandLineArgsParser: --name=value or --name (value "");
// repeated options join their values with ','. Other arguments are ignored.
inline std::vector<std::pair<String, String>> parse_args(const std::vector<String> &argv) {
    std::vector<std::pair<String, String>> out;
    for (const String &a : argv) {
        if (a.compare(0, 2, "--") != 0) continue;
        String opt = a.substr(2), name = opt, value;
        bool has_value = false;
        std::size_t eq = opt.find('=');
        if (eq != String::npos) {
            name = opt.substr(0, eq);
            value = opt.substr(eq + 1);
            has_value = true;
        }
        if (name.empty()) throw fail("IllegalArgumentException", "Invalid argument syntax: " + a);
        auto it = std::find_if(out.begin(), out.end(), [&](const auto &p) { return p.first == name; });
        if (it == out.end()) {
            out.emplace_back(name, value);
        } else if (has_value) {
            it->second += it->second.empty() ? value : "," + value;
        }
    }
    return out;
}

inline int parse_level(const String &value, const String &key) {
    static const char *const names[] = {"TRACE", "DEBUG", "INFO", "WARN", "ERROR", "OFF"};
    String v = upper(trim(value));
    for (int i = 0; i < 6; i++) {
        if (v == names[i]) return i;
    }
    throw fail("IllegalArgumentException", "Invalid logging level '" + value + "' for '" + key +
                                               "' (expected TRACE, DEBUG, INFO, WARN, ERROR or OFF)");
}

// logging.level.root (default INFO) and logging.level.<prefix>.
inline void apply_logging(const State &s) {
    static const String prefix = "logging.level.";
    rt::LogLevels levels;
    levels.root = parse_level(s.property_or(prefix + "root", "INFO"), prefix + "root");
    for (const String &k : s.keys()) {
        if (k.compare(0, prefix.size(), prefix) != 0 || k == prefix + "root") continue;
        String name = k.substr(prefix.size());
        bool seen = false;
        for (const auto &l : levels.prefixes) seen = seen || l.first == name;
        if (!seen) levels.prefixes.emplace_back(name, parse_level(s.property_or(k, ""), k));
    }
    rt::set_log_levels(std::move(levels));
}

// Applies the [logs] settings; set by <coil/boot/logs.hpp>.
using ApplyLogs = void (*)(const State &);
inline ApplyLogs &apply_logs() {
    static ApplyLogs hook = nullptr;
    return hook;
}

inline Boolean flag(const State &s, const String &key, Boolean def) {
    Nullable<String> v = s.property(key);
    if (v.is_null()) return def;
    Nullable<Boolean> b = to_boolean(v.unchecked());
    return b.is_null() ? def : b.unchecked();
}

inline Int positive(const State &s, const String &key, Int def) {
    Nullable<Int> n;
    convert(s.property_or(key, rt::str(def)), n);
    if (n.is_null() || n.unchecked() < 1 || n.unchecked() > 10000) {
        throw fail("IllegalArgumentException", "Invalid value for '" + key + "': " + rt::str(n) + " (expected 1 to 10000)");
    }
    return n.unchecked();
}

// Spring's DataSize: "500MB", "2GB", or a number of bytes; -1. -2: none of these.
inline std::int64_t data_size(const String &value) {
    String v = upper(trim(value));
    if (v == "-1") return -1;
    std::size_t digits = 0;
    while (digits < v.size() && v[digits] >= '0' && v[digits] <= '9') digits++;
    String unit = trim(v.substr(digits));
    int shift = unit.empty() || unit == "B" ? 0 : unit == "KB" ? 10 : unit == "MB" ? 20 : unit == "GB" ? 30 : unit == "TB" ? 40 : -1;
    if (shift < 0 || digits == 0 || digits > 15) return -2;
    std::int64_t n = std::stoll(v.substr(0, digits));
    return n > (std::numeric_limits<std::int64_t>::max() >> shift) ? -2 : n << shift;
}

// A size setting; -1, no limit, only where `unlimited` allows it.
inline std::int64_t size_setting(const State &s, const String &key, std::int64_t def, bool unlimited = true) {
    Nullable<String> v = s.property(key);
    if (v.is_null()) return def;
    std::int64_t n = data_size(v.unchecked());
    if (n == -2 || (n == -1 && !unlimited)) {
        throw fail("IllegalArgumentException", "Invalid value '" + v.unchecked() + "' for '" + key +
                                                   "' (expected a data size such as 512KB, 10MB or 2GB" +
                                                   (unlimited ? ", or -1 for no limit)" : ")"));
    }
    return n;
}

// server.max-http-request-header-size
inline std::size_t header_size(const State &s) {
    const String key = "server.max-http-request-header-size";
    std::int64_t n = size_setting(s, key, 8 * 1024, false);
    if (n < 1024 || n > 16 * 1024 * 1024) {
        throw fail("IllegalArgumentException",
                   "Invalid value '" + s.property_or(key, "") + "' for '" + key + "' (expected 1KB to 16MB)");
    }
    return static_cast<std::size_t>(n);
}

// The settings for request bodies and uploads.
inline web::detail::UploadLimits upload_limits(const State &s) {
    web::detail::UploadLimits l;
    l.max_file = size_setting(s, "coil.servlet.multipart.max-file-size", l.max_file);
    l.max_request = size_setting(s, "coil.servlet.multipart.max-request-size", l.max_request);
    l.threshold = size_setting(s, "coil.servlet.multipart.file-size-threshold", l.threshold, false);
    l.location = s.property_or("coil.servlet.multipart.location", "");
    l.max_form = size_setting(s, "server.tomcat.max-http-form-post-size", l.max_form);
    l.max_swallow = size_setting(s, "server.tomcat.max-swallow-size", l.max_swallow);
    l.max_part_header = size_setting(s, "server.tomcat.max-part-header-size", l.max_part_header);
    const String parts = "server.tomcat.max-part-count";
    Nullable<Int> count;
    convert(s.property_or(parts, "50"), count);
    if (count.is_null() || count.unchecked() < -1) {
        throw fail("IllegalArgumentException", "Invalid value for '" + parts + "': " + rt::str(count));
    }
    l.max_parts = count.unchecked();
    const String timeout = "server.tomcat.connection-timeout";
    Nullable<String> wait = s.property(timeout);
    if (!wait.is_null()) l.timeout_ms = parse_interval(wait.unchecked()).count();
    if (l.timeout_ms <= 0) throw fail("IllegalArgumentException", "Invalid value for '" + timeout + "': it must be positive");
    return l;
}

// server.error.include-message, server.error.include-binding-errors
inline web::ErrorHandling::Include error_include(const State &s, const String &key) {
    String v = lower(trim(s.property_or(key, "never")));
    if (v == "never") return web::ErrorHandling::Never;
    if (v == "always") return web::ErrorHandling::Always;
    if (v == "on_param" || v == "on-param") return web::ErrorHandling::OnParam;
    throw fail("IllegalArgumentException", "Invalid value '" + v + "' for '" + key + "' (expected never, always or on_param)");
}

inline void print_banner(const State &s, const Logger &log) {
    String mode = lower(trim(s.property_or("coil.main.banner-mode", "console")));
    if (mode == "off") return;
    if (mode != "console" && mode != "log") {
        throw fail("IllegalArgumentException",
                   "Invalid value '" + mode + "' for 'coil.main.banner-mode' (expected console, log or off)");
    }
    static const char *const art[] = {
        "   ______      _ __",
        "  / ____/___  (_) /",
        " / /   / __ \\/ / /",
        "/ /___/ /_/ / / /",
        "\\____/\\____/_/_/",
    };
    std::vector<String> lines(art, art + 5);
    lines.push_back(String(" :: Coil ::                (v") + s.info->coil_version + ")");
    if (mode == "log") {
        for (const String &l : lines) log.info("{}", l);
        return;
    }
    String text = "\n";
    for (const String &l : lines) text += l + "\n";
    text += "\n";
    std::fwrite(text.data(), 1, text.size(), stdout);
    std::fflush(stdout);
}

inline String seconds_since(std::chrono::steady_clock::time_point t) {
    double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count();
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.3f", secs);
    return buf;
}

} // namespace detail

// A context's bean factory, for generated coil_boot_context(): defines the
// beans and the handler methods, then creates the beans in Spring's order.
class Context {
public:
    explicit Context(detail::State &s) : s_(s) {}

    template <class T>
    void define(const char *name, bool primary = false);
    // A @Bean method's bean: make(ctx, injector) calls the method.
    template <class R, class F>
    void define_factory(const char *name, const char *qualified, const char *method, bool primary, F make);
    // The bean with this name, stored as B (the compiler knows which).
    template <class B>
    std::shared_ptr<Nullable<B>> named(const char *name);
    template <class T>
    void route(const char *method, const char *path, const char *produces, const char *handler,
               void (*fn)(T &, web::Exchange &), std::shared_ptr<const web::cors::Rules> cors = nullptr);
    // A @RestControllerAdvice or @ControllerAdvice class.
    template <class T>
    void advice();
    // A @Scheduled method; `name` is "shop.Cleaner.sweep".
    template <class T>
    void schedule(const char *name, ScheduleText when, void (*fn)(T &));
    // The bean of type T, created (with its dependencies) on first need.
    template <class T>
    std::shared_ptr<Nullable<T>> get();
    // Creates every bean, in registration order, then binds the routes and
    // the @Scheduled methods.
    void refresh();
    // Does @Profile's expression match?
    bool accepts(const char *profiles) const { return s_.accepts(profiles); }
    bool has_routes() const { return has_routes_; }
    // Routes that only after_refresh() adds (coil.web.socket's).
    void serves() { has_routes_ = true; }
    detail::State &state() { return s_; }
    // Runs once every bean exists, with the routes and @Scheduled methods.
    void after_refresh(std::function<void()> f) { binders_.push_back(std::move(f)); }

    void add(detail::BeanDef d);

private:
    std::shared_ptr<void> instance(detail::BeanDef &d);
    template <class T>
    static std::shared_ptr<void> create(Context &ctx, detail::BeanDef &d);

    detail::State &s_;
    std::vector<std::function<void()>> binders_;
    std::map<String, String> mappings_; // "GET /x" -> its handler
    bool has_routes_ = false;
};

// @Value and @Autowired field injection, for generated coil_boot_inject().
class Injector {
public:
    Injector(Context &ctx, String bean) : ctx_(ctx), bean_(std::move(bean)) {}

    template <class F>
    void field(const char *name, const char *expr, Nullable<F> &slot) {
        String text;
        try {
            std::vector<String> visiting;
            text = ctx_.state().resolve(expr, true, visiting);
        } catch (const Panic &e) {
            throw error(name, e.what());
        }
        try {
            detail::convert(text, slot);
        } catch (const Panic &e) {
            throw error(name, "Failed to convert value \"" + text + "\"; " + e.what());
        }
    }

    const detail::State &state() const { return ctx_.state(); }
    const String &bean() const { return bean_; }

    // An @Autowired field (Spring's AutowiredFieldElement): bean `bean`,
    // stored as B, created first if need be.
    template <class B, class D>
    void autowire(const char *field, const char *bean, Shared<D> &slot) {
        slot = share<D>(dependency<B>(bean, String("field '") + field + "'"));
    }
    // A constructor or @Bean method parameter of a component type: shares the bean.
    template <class B, class D>
    Shared<D> shared(const char *where, const char *bean) {
        return share<D>(dependency<B>(bean, where));
    }
    // A parameter of a library type: a copy of the bean.
    template <class B, class D>
    Nullable<D> copy(const char *where, const char *bean) {
        return Nullable<D>(*dependency<B>(bean, where));
    }
    // Where profiles decide which bean there is: each B is how the bean of the
    // same place in `names` is stored. `name` is the field's or parameter's.
    template <class D, class... B>
    Shared<D> shared_of(const char *where, const char *type, const char *name, std::initializer_list<const char *> names) {
        Shared<D> out;
        pick<B...>(where, type, name, names, [&](auto tag, const char *bean) {
            out = shared<typename decltype(tag)::type, D>(where, bean);
        });
        return out;
    }
    template <class D, class... B>
    Nullable<D> copy_of(const char *where, const char *type, const char *name, std::initializer_list<const char *> names) {
        Nullable<D> out;
        pick<B...>(where, type, name, names, [&](auto tag, const char *bean) {
            out = copy<typename decltype(tag)::type, D>(where, bean);
        });
        return out;
    }

    // A parameter with @Value.
    template <class F>
    Nullable<F> value(const char *where, const char *expr) {
        String text;
        Nullable<F> out;
        try {
            std::vector<String> visiting;
            text = ctx_.state().resolve(expr, true, visiting);
            detail::convert(text, out);
        } catch (const Panic &e) {
            throw detail::InjectionError(detail::fail("UnsatisfiedDependencyException",
                                              "Error creating bean with name '" + bean_ +
                                                  "': Unsatisfied dependency expressed through " + where + ": " +
                                                  e.what()));
        }
        return out;
    }

private:
    template <class T>
    struct Tag {
        using type = T;
    };
    // The one that exists; of several, the @Primary one, or the one with the
    // injection point's name.
    template <class... B, class F>
    void pick(const char *where, const char *type, const char *name, std::initializer_list<const char *> names, F &&use) {
        const std::type_index types[] = {std::type_index(typeid(B))...};
        std::vector<std::size_t> found, primary, named;
        String all;
        for (std::size_t i = 0; i < names.size(); i++) {
            const char *bean = names.begin()[i];
            for (const detail::BeanDef &d : ctx_.state().beans) {
                if (d.name != bean || d.type != types[i]) continue;
                found.push_back(i);
                if (d.primary) primary.push_back(i);
                if (d.name == name) named.push_back(i);
                all += (all.empty() ? "" : ",") + d.name;
            }
        }
        if (found.size() > 1 && !primary.empty()) found = primary;
        if (found.size() > 1 && primary.empty() && !named.empty()) found = named;
        if (found.size() != 1) {
            String why = found.empty() ? String("NoSuchBeanDefinitionException: No qualifying bean of type '") + type +
                                             "' available"
                                       : String("NoUniqueBeanDefinitionException: No qualifying bean of type '") + type +
                                             "' available: expected single matching bean but found " +
                                             std::to_string(found.size()) + ": " + all;
            throw detail::InjectionError(detail::fail("UnsatisfiedDependencyException",
                                              "Error creating bean with name '" + bean_ +
                                                  "': Unsatisfied dependency expressed through " + where + ": " + why));
        }
        std::size_t i = 0;
        (void)((i++ == found[0] ? (use(Tag<B>(), names.begin()[found[0]]), true) : false) || ...);
    }

    template <class D, class B>
    static Shared<D> share(std::shared_ptr<Nullable<B>> b) {
        if constexpr (std::is_same_v<D, B>) {
            return Shared<D>(std::move(b));
        } else {
            return Shared<D>(Shared<D>::alias(b));
        }
    }

    template <class B>
    std::shared_ptr<Nullable<B>> dependency(const char *bean, const String &where) {
        try {
            return ctx_.named<B>(bean);
        } catch (const Panic &e) {
            String why = e.what();
            for (const char *p : {"BeanCreationException: ", "UnsatisfiedDependencyException: "}) {
                if (why.compare(0, std::strlen(p), p) == 0) why = why.substr(std::strlen(p));
            }
            throw detail::InjectionError(detail::fail("UnsatisfiedDependencyException",
                                              "Error creating bean with name '" + bean_ +
                                                  "': Unsatisfied dependency expressed through " + where + ": " + why));
        }
    }

    Panic error(const char *field, const String &why) const {
        return detail::fail("BeanCreationException", "Error creating bean with name '" + bean_ +
                                                         "': Injection of @Value field '" + field + "' failed; " + why);
    }
    Context &ctx_;
    String bean_;
};

template <class T>
void Context::define(const char *name, bool primary) {
    add(detail::BeanDef{name, T::coil_qualified, std::type_index(typeid(T)), &Context::create<T>, nullptr, false, primary,
                        detail::poly_of<T>(), {}});
}

// Two beans can have one name only if no profile makes both.
inline void Context::add(detail::BeanDef d) {
    for (const detail::BeanDef &o : s_.beans) {
        if (o.name != d.name) continue;
        throw detail::fail("BeanDefinitionOverrideException", "Invalid bean definition with name '" + d.name + "' of type '" +
                                                                  d.qualified + "': there is already one, of type '" +
                                                                  o.qualified + "'");
    }
    const auto mock = s_.replaced.find(d.name);
    if (mock != s_.replaced.end()) d.create = [make = mock->second](Context &, detail::BeanDef &) { return make(); };
    s_.beans.push_back(std::move(d));
}

template <class R, class F>
void Context::define_factory(const char *name, const char *qualified, const char *method, bool primary, F make) {
    auto create = [make, method](Context &ctx, detail::BeanDef &d) -> std::shared_ptr<void> {
        Injector inject(ctx, d.name);
        try {
            return std::make_shared<Nullable<R>>(make(ctx, inject));
        } catch (const detail::InjectionError &) {
            throw;
        } catch (const Panic &e) {
            throw detail::fail("BeanCreationException", "Error creating bean with name '" + d.name +
                                                            "': Failed to instantiate [" + d.qualified +
                                                            "]: Factory method '" + method + "' threw exception; " +
                                                            e.what());
        }
    };
    add(detail::BeanDef{name, qualified, std::type_index(typeid(R)), create, nullptr, false, primary, detail::poly_of<R>(), {}});
}

template <class B>
std::shared_ptr<Nullable<B>> Context::named(const char *name) {
    for (detail::BeanDef &d : s_.beans) {
        if (d.name != name) continue;
        if (d.type != std::type_index(typeid(B))) break; // the compiler resolved it: a bug if so
        return std::static_pointer_cast<Nullable<B>>(instance(d));
    }
    throw detail::fail("NoSuchBeanDefinitionException", String("No bean named '") + name + "' available");
}

namespace detail {
// Classes with @ExceptionHandler methods have a coil_handle_error().
template <class T, class = void>
struct has_error_handlers : std::false_type {};
template <class T>
struct has_error_handlers<T, std::void_t<decltype(&T::coil_handle_error)>> : std::true_type {};

template <class T>
web::ErrorHandler error_handler_of(std::shared_ptr<Nullable<T>> bean) {
    if constexpr (has_error_handlers<T>::value) {
        return [bean = std::move(bean)](web::Exchange &x, const web::ErrorChain &chain, std::size_t level) {
            return T::coil_handle_error(bean->get("bean"), x, chain, level);
        };
    } else {
        return nullptr;
    }
}
} // namespace detail

template <class T>
void Context::advice() {
    binders_.push_back([this] {
        if (web::ErrorHandler h = detail::error_handler_of<T>(get<T>())) s_.errors.advice.push_back(std::move(h));
    });
}

template <class T>
void Context::route(const char *method, const char *path, const char *produces, const char *handler,
                    void (*fn)(T &, web::Exchange &), std::shared_ptr<const web::cors::Rules> cors) {
    has_routes_ = true;
    binders_.push_back([this, method, path, produces, handler, fn, cors] {
        std::shared_ptr<Nullable<T>> bean = get<T>();
        const auto mapped = mappings_.emplace(String(method ? method : "*") + " " + path, handler);
        if (!mapped.second) { // the compiler tells, but where profiles decide
            throw detail::fail("IllegalStateException", String("Ambiguous mapping. Cannot map '") + handler + "' to {" +
                                                            mapped.first->first + "}: There is already '" +
                                                            mapped.first->second + "' mapped");
        }
        s_.routes.push_back(web::make_route(method, path, produces, handler,
                                            [bean, fn, state = &s_](web::Exchange &x) {
                                                x.settings = [state](const String &key) { return state->property(key); };
                                                fn(bean->get("bean"), x);
                                            },
                                            cors,
                                            detail::error_handler_of<T>(bean)));
    });
}

template <class T>
void Context::schedule(const char *name, ScheduleText when, void (*fn)(T &)) {
    binders_.push_back([this, name, when, fn] {
        std::shared_ptr<Nullable<T>> bean = get<T>();
        detail::Scheduler::Task t{when.kind, name, [bean, fn] { fn(bean->get("bean")); }};
        try {
            std::vector<String> visiting;
            String text = detail::trim(s_.resolve(when.text, true, visiting));
            if (text == "-") return; // Spring's way to turn a method off in the settings
            if (when.kind == ScheduleText::Cron) {
                char why[256];
                if (!coil_cron_parse(text.c_str(), &t.cron, why, sizeof why)) {
                    throw detail::fail("IllegalArgumentException", why);
                }
            } else {
                t.every = detail::parse_interval(text);
                if (t.every.count() < 1) throw detail::fail("IllegalArgumentException", "the interval must be positive");
            }
            if (when.initial) t.initial = detail::parse_interval(s_.resolve(when.initial, true, visiting));
        } catch (const Panic &e) {
            throw detail::fail("IllegalStateException",
                               String("Encountered invalid @Scheduled method '") + name + "': " + e.what());
        }
        s_.scheduler->add(std::move(t));
    });
}

template <class T>
std::shared_ptr<Nullable<T>> Context::get() {
    for (detail::BeanDef &d : s_.beans) {
        if (d.type == std::type_index(typeid(T))) return std::static_pointer_cast<Nullable<T>>(instance(d));
    }
    throw detail::fail("NoSuchBeanDefinitionException",
                       String("No qualifying bean of type '") + T::coil_qualified + "' available");
}

inline std::shared_ptr<void> Context::instance(detail::BeanDef &d) {
    if (d.instance) return d.instance;
    if (d.creating) {
        throw detail::fail("BeanCurrentlyInCreationException",
                           "Error creating bean with name '" + d.name +
                               "': Requested bean is currently in creation: Is there an unresolvable circular reference?");
    }
    d.creating = true;
    d.instance = d.create(*this, d);
    d.creating = false;
    return d.instance;
}

// Constructor, injection (fields in declaration order), @PostConstruct; then
// the bean is registered for @PreDestroy.
template <class T>
std::shared_ptr<void> Context::create(Context &ctx, detail::BeanDef &d) {
    auto bean = std::make_shared<Nullable<T>>();
    Injector inject(ctx, d.name);
    try {
        *bean = T::coil_boot_new(inject); // the constructor's dependencies first
    } catch (const detail::InjectionError &) {
        throw;
    } catch (const Panic &e) {
        throw detail::fail("BeanCreationException", "Error creating bean with name '" + d.name +
                                                        "': Failed to instantiate [" + d.qualified +
                                                        "]: Constructor threw exception; " + e.what());
    }
    T &obj = bean->get("bean");
    obj.coil_boot_inject(inject);
    obj.coil_boot_init(d.name);
    String name = d.name;
    ctx.s_.destroys.push_back([bean, name] { bean->get("bean").coil_boot_destroy(name); });
    return bean;
}

inline void Context::refresh() {
    for (detail::BeanDef &d : s_.beans) instance(d);
    for (auto &b : binders_) b();
}

// A @PostConstruct method: a failure fails the application's start.
template <class Fn>
inline void init_call(const String &bean, const char *method, Fn &&fn) {
    try {
        fn();
    } catch (const Panic &e) {
        throw detail::fail("BeanCreationException", "Error creating bean with name '" + bean +
                                                        "': Invocation of init method '" + method + "' failed; " +
                                                        e.what());
    }
}

// A @PreDestroy method: a failure is logged and the shutdown continues.
template <class Fn>
inline void destroy_call(const String &bean, const char *method, Fn &&fn) {
    try {
        fn();
    } catch (const std::exception &e) {
        detail::boot_log().warn("Invocation of destroy method '{}' failed on bean with name '{}': {}", String(method),
                                bean, String(e.what()));
    }
}

// ---- Environment / ApplicationContext (handles) -------------------------------

namespace detail {

// ApplicationContext.getBean: by type, which can be a supertype of the bean,
// and by name if given.
template <class T>
Nullable<T> &find_bean(State &s, const String *name) {
    auto matches = [](BeanDef &d) {
        if (d.type == std::type_index(typeid(T))) return true;
        if constexpr (std::is_base_of_v<Poly, T> && is_poly<T>::value) {
            const Poly *p = d.poly ? d.poly(d.instance) : nullptr;
            return p && dynamic_cast<const T *>(p) != nullptr;
        }
        return false;
    };
    const String type = rt::class_name_of<T>();
    std::vector<BeanDef *> found;
    for (BeanDef &d : s.beans) {
        if (!d.instance || (name && d.name != *name)) continue;
        if (matches(d)) {
            found.push_back(&d);
        } else if (name) {
            throw fail("BeanNotOfRequiredTypeException", "Bean named '" + *name + "' is expected to be of type '" + type +
                                                             "' but was actually of type '" + d.qualified + "'");
        }
    }
    if (found.size() > 1) {
        std::vector<BeanDef *> primary;
        for (BeanDef *d : found) {
            if (d->primary) primary.push_back(d);
        }
        if (primary.size() == 1) found = primary;
    }
    if (found.empty()) {
        throw fail("NoSuchBeanDefinitionException",
                   name ? "No bean named '" + *name + "' available" : "No qualifying bean of type '" + type + "' available");
    }
    if (found.size() > 1) {
        String names;
        for (BeanDef *d : found) names += (names.empty() ? "" : ",") + d->name;
        throw fail("NoUniqueBeanDefinitionException", "No qualifying bean of type '" + type +
                                                          "' available: expected single matching bean but found " +
                                                          rt::str(static_cast<Int>(found.size())) + ": " + names);
    }
    BeanDef &d = *found[0];
    if (d.type == std::type_index(typeid(T))) return *std::static_pointer_cast<Nullable<T>>(d.instance);
    if constexpr (std::is_base_of_v<Poly, T> && is_poly<T>::value) {
        std::lock_guard<std::mutex> lock(s.aliases);
        std::shared_ptr<void> &slot = d.aliases[std::type_index(typeid(T))];
        if (!slot) {
            T *object = dynamic_cast<T *>(const_cast<Poly *>(d.poly(d.instance)));
            auto holder = std::make_shared<std::pair<std::shared_ptr<void>, Nullable<T>>>(d.instance,
                                                                                          Nullable<T>::borrow(object));
            slot = std::shared_ptr<void>(holder, &holder->second);
        }
        return *static_cast<Nullable<T> *>(slot.get());
    }
    throw fail("NoSuchBeanDefinitionException", "No qualifying bean of type '" + type + "' available");
}

} // namespace detail

class Environment : public Object {
public:
    static constexpr bool coil_handle = true;
    Environment() = default;
    explicit Environment(std::shared_ptr<detail::State> s) : s_(std::move(s)) {}

    Nullable<String> getProperty(const Nullable<String> &key) {
        return s_->property(rt::need(key, "getProperty() key is null"));
    }
    Nullable<String> getProperty(const Nullable<String> &key, const Nullable<String> &def) {
        Nullable<String> v = getProperty(key);
        return v.is_null() ? def : v;
    }
    Nullable<Boolean> containsProperty(const Nullable<String> &key) {
        String v;
        return s_->lookup(rt::need(key, "containsProperty() key is null"), v);
    }
    Nullable<String> getRequiredProperty(const Nullable<String> &key) {
        Nullable<String> v = getProperty(key);
        if (v.is_null()) throw detail::fail("IllegalStateException", "Required key '" + key.unchecked() + "' not found");
        return v;
    }
    Nullable<String> resolvePlaceholders(const Nullable<String> &text) {
        std::vector<String> visiting;
        return s_->resolve(rt::need(text, "resolvePlaceholders() argument is null"), false, visiting);
    }
    Nullable<String> resolveRequiredPlaceholders(const Nullable<String> &text) {
        std::vector<String> visiting;
        return s_->resolve(rt::need(text, "resolveRequiredPlaceholders() argument is null"), true, visiting);
    }

    Nullable<util::List<String>> getActiveProfiles() { return listed(s_->profiles); }
    Nullable<util::List<String>> getDefaultProfiles() { return listed(s_->default_profiles); }
    // True if one of these profile expressions matches.
    Nullable<Boolean> matchesProfiles(const Nullable<util::List<String>> &expressions) {
        for (const auto &e : rt::need(expressions, "matchesProfiles() argument is null").coil_items()) {
            if (s_->accepts(rt::need(e, "matchesProfiles() argument is null"))) return true;
        }
        return false;
    }

    String coil_str() const { return "Environment[application=" + s_->id + "]"; }
    bool coil_eq(const Environment &o) const { return s_ == o.s_; }
    Int coil_hash() const { return static_cast<Int>(s_->number); }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<Environment> &o) { return !o.is_null() && coil_eq(o.unchecked()); }

private:
    static util::List<String> listed(const std::vector<String> &names) {
        util::List<String> out;
        for (const String &n : names) out.add(Nullable<String>(n));
        return out;
    }
    std::shared_ptr<detail::State> s_;
};

class ApplicationContext : public Object {
public:
    static constexpr bool coil_handle = true;
    ApplicationContext() = default;
    explicit ApplicationContext(std::shared_ptr<detail::State> s) : s_(std::move(s)) {}

    Nullable<String> getId() { return s_->id; }
    Nullable<Environment> getEnvironment() { return Environment(s_); }
    Nullable<Boolean> isActive() { return s_->active.load(); }
    Nullable<Boolean> isRunning() { return s_->active.load(); }
    Nullable<Int> getStartupDate() { return s_->startup_date; }
    void close() { detail::close(*s_); }
    Nullable<Boolean> containsBean(const Nullable<String> &name) {
        const String &n = rt::need(name, "containsBean() name is null");
        for (const auto &d : s_->beans) {
            if (d.name == n) return true;
        }
        return false;
    }
    // The bean itself, as with an @Autowired field: methods called on the
    // result change the bean, and a variable that it is stored in has a copy.
    template <class T>
    Nullable<T> &getBean(const Nullable<lang::Class<T>> &) {
        return detail::find_bean<T>(*s_, nullptr);
    }
    template <class T>
    Nullable<T> &getBean(const Nullable<String> &name, const Nullable<lang::Class<T>> &) {
        return detail::find_bean<T>(*s_, &rt::need(name, "getBean() name is null"));
    }
    Nullable<Int> getBeanDefinitionCount() { return static_cast<Int>(s_->beans.size()); }
    Nullable<util::List<String>> getBeanDefinitionNames() {
        util::List<String> names;
        for (const auto &d : s_->beans) names.add(Nullable<String>(d.name));
        return names;
    }

    String coil_str() const {
        return "ApplicationContext[id=" + s_->id + ", application=" + s_->qualified +
               ", active=" + (s_->active.load() ? "true" : "false") + "]";
    }
    bool coil_eq(const ApplicationContext &o) const { return s_ == o.s_; }
    Int coil_hash() const { return static_cast<Int>(s_->number); }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<ApplicationContext> &o) { return !o.is_null() && coil_eq(o.unchecked()); }

private:
    std::shared_ptr<detail::State> s_;
};

namespace detail {

template <class C>
struct class_of;
template <class T>
struct class_of<lang::Class<T>> {
    using type = T;
};
template <class T>
struct class_of<Nullable<lang::Class<T>>> {
    using type = T;
};

template <class T>
inline ApplicationContext start(const std::vector<String> &argv, const std::function<void(State &)> &prepare = {}) {
    using clock = std::chrono::steady_clock;
    auto t0 = clock::now();
    Registry &r = registry();
    std::lock_guard<std::recursive_mutex> lk(r.lifecycle);
    install();
    auto s = std::make_shared<State>();
    s->info = &app_info();
    s->qualified = T::coil_qualified;
    s->simple = T::coil_simple;
    s->bean_name = decapitalize(s->simple);
    s->number = ++r.next;
    s->id = s->info->name;
    s->startup_date = std::chrono::duration_cast<std::chrono::milliseconds>(
                          std::chrono::system_clock::now().time_since_epoch())
                          .count();
    if (prepare) prepare(*s);
    static const Logger log(T::coil_qualified);
    try {
        s->args = parse_args(argv);
        load_config(*s);
        s->id = s->property_or("coil.application.name", "application");
        apply_logging(*s);
        if (apply_logs()) apply_logs()(*s);
        print_banner(*s, log);
        bool startup_info = flag(*s, "coil.main.log-startup-info", true);
        if (startup_info) {
            String version = s->property_or("coil.application.version", "");
            log.info("Starting {}{} with PID {}", s->simple, version.empty() ? String() : " v" + version,
                     Int(process_id()));
        }
        if (startup_info && !s->profiles.empty()) {
            String names;
            for (const String &p : s->profiles) names += (names.empty() ? "\"" : ", \"") + p + "\"";
            log.info("The following {} profile{} active: {}", Int(s->profiles.size()), String(s->profiles.size() == 1 ? " is" : "s are"),
                     names);
        }
        Context ctx(*s);
        T::coil_boot_context(ctx);
        String type = lower(trim(s->property_or("coil.main.web-application-type", "servlet")));
        if (type != "servlet" && type != "none") {
            throw fail("IllegalArgumentException", "Invalid value '" + type +
                                                       "' for 'coil.main.web-application-type' (expected servlet or none)");
        }
        bool web = ctx.has_routes() && type == "servlet";
        Nullable<Int> port = Int(8080);
        static const Logger server_log("coil.web.server.CoilWebServer");
        auto prepare_web = [&] {
            if (!s->listener) {
                convert(s->property_or("server.port", "8080"), port);
                if (port.is_null() || port.unchecked() < 0 || port.unchecked() > 65535) {
                    throw fail("IllegalArgumentException", "Invalid value for 'server.port': " + rt::str(port));
                }
            }
            s->errors.message = error_include(*s, "server.error.include-message");
            s->errors.binding_errors = error_include(*s, "server.error.include-binding-errors");
            if (!s->listener) server_log.info("Coil web server initialized with port {} (http)", port);
        };
        if (web) prepare_web();
        auto scheduler_threads = static_cast<std::size_t>(positive(*s, "coil.task.scheduling.pool.size", 1));
        try {
            ctx.refresh();
            // Static folders without controllers: known once the beans are.
            if (!web && type == "servlet" && s->errors.resources) {
                web = true;
                prepare_web();
            }
            if (web) {
                s->server = std::make_unique<web::Server>(s->routes, s->handler, s->errors);
                s->server->header_limit(header_size(*s));
                s->server->upload_limits(upload_limits(*s));
                if (s->listener) {
                    s->listener(*s->server);
                } else {
                    s->server->bind(s->property_or("server.address", ""), port.unchecked());
                    s->server_props.emplace_back("local.server.port", rt::str(s->server->port()));
                }
                s->server->start(static_cast<std::size_t>(positive(*s, "server.threads.max", 200)));
                if (s->listener) {
                    server_log.info("Coil web server started at {} with context path '/'", s->listener_url);
                } else {
                    server_log.info("Coil web server started on port {} (http) with context path '/'", s->server->port());
                }
            }
        } catch (const std::exception &) {
            stop_tasks(*s);
            destroy_beans(*s);
            throw;
        }
        s->keep_alive = flag(*s, "coil.main.keep-alive", false);
        s->holds_process = s->keep_alive || s->server || !s->scheduler->empty();
        s->active = true;
        s->scheduler->start(scheduler_threads);
        if (s->holds_process) r.keep_alive_open++;
        r.contexts.push_back(s);
        if (startup_info) {
            log.info("Started {} in {} seconds (process running for {})", s->simple, seconds_since(t0),
                     seconds_since(process_start));
        }
    } catch (const std::exception &) {
        boot_log().error("Application run failed");
        throw;
    }
    return ApplicationContext(s);
}

inline std::vector<String> strings(const Nullable<util::List<String>> &args) {
    std::vector<String> out;
    for (const auto &a : rt::need(args, "run() args is null").coil_items()) {
        if (!a.is_null()) out.push_back(a.unchecked());
    }
    return out;
}

template <class C>
inline void need_class(const C &cls) {
    if constexpr (!std::is_same_v<C, lang::Class<typename class_of<C>::type>>) {
        rt::need(cls, "run() primary source is null");
    }
}

} // namespace detail

class CoilApplication {
public:
    template <class C>
    static Nullable<ApplicationContext> run(const C &cls) {
        detail::need_class(cls);
        return detail::start<typename detail::class_of<C>::type>({});
    }
    template <class C>
    static Nullable<ApplicationContext> run(const C &cls, const Nullable<util::List<String>> &args) {
        detail::need_class(cls);
        return detail::start<typename detail::class_of<C>::type>(detail::strings(args));
    }
    // run(X.class, argc, argv): argc is accepted and ignored, as argv knows its size.
    template <class C>
    static Nullable<ApplicationContext> run(const C &cls, const Nullable<Int> &, const Nullable<util::List<String>> &args) {
        detail::need_class(cls);
        return detail::start<typename detail::class_of<C>::type>(detail::strings(args));
    }
    // SpringApplication.exit: closes the context; the exit code is 0.
    static Nullable<Int> exit(const Nullable<ApplicationContext> &ctx) {
        ApplicationContext c = rt::need(ctx, "exit() context is null");
        c.close();
        return Int(0);
    }
};

} // namespace boot
} // namespace coil

// Web security needs the boot context; included last, whichever header came first.
#include <coil/security/web.hpp>
