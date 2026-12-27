// Static folders: Spring's ResourceHandlerRegistry, and how a request's path
// becomes a file under a location. Then WebMvcConfigurer. Included at the end
// of <coil/web/cors.hpp>.
//
// The path is matched as coil.security's rules and the routes see it: segments
// percent-decoded, empty ones skipped. Whatever could name a file in another
// way than that is refused, so that nothing is fetched past a rule.
#pragma once

#include <coil/io/io.hpp>

namespace coil {
namespace web {

// One addResourceHandler() call.
struct ResourceMapping {
    std::vector<String> patterns;
    std::vector<String> locations; // absolute, with '/'
    std::optional<Int> cache_period;
};

namespace resources {

// Could this decoded segment mean anything but the one name it spells?
inline bool safe_segment(const String &s) {
    if (s.empty() || s == "." || s == "..") return false;
    for (char c : s) {
        if (static_cast<unsigned char>(c) < 0x20 || c == 0x7f || c == '/' || c == '\\') return false;
    }
#ifdef _WIN32
    // Drive letters, alternate data streams and wildcards; "a." and "a " are "a".
    if (s.find_first_of(":*?\"<>|") != String::npos || s.back() == '.' || s.back() == ' ') return false;
    // Devices, with any extension: "NUL.txt".
    String base = s.substr(0, s.find('.'));
    while (!base.empty() && base.back() == ' ') base.pop_back();
    base = boot::detail::upper(base);
    if (base == "CON" || base == "PRN" || base == "AUX" || base == "NUL" || base == "CONIN$" || base == "CONOUT$" ||
        base == "CLOCK$") {
        return false;
    }
    if (base.compare(0, 3, "COM") == 0 || base.compare(0, 3, "LPT") == 0) {
        String port = base.substr(3);
        if ((port.size() == 1 && port[0] >= '0' && port[0] <= '9') || port == "\xc2\xb9" || port == "\xc2\xb2" ||
            port == "\xc2\xb3") {
            return false;
        }
    }
#endif
    return true;
}

// Is `name` the name that the directory has for it? A file system that ignores
// case (or has short names) finds "PRIVATE" and "PRIVAT~1" too, which a rule
// for "private" doesn't match.
inline bool exact_name(const String &dir, const String &name) {
#ifdef _WIN32
    WIN32_FIND_DATAW found;
    HANDLE h = FindFirstFileW(boot::files::wide(dir + "/" + name).c_str(), &found);
    if (h == INVALID_HANDLE_VALUE) return false;
    FindClose(h);
    return boot::files::narrow(found.cFileName) == name;
#else
#ifndef __APPLE__
    // Reading the directory is only needed where another spelling could find
    // the same file.
    struct stat st, other;
    String path = dir + "/" + name, swapped = path;
    if (::stat(path.c_str(), &st) != 0) return false;
    bool other_case = false, doubt = name.back() == '.' || name.back() == ' ';
    for (std::size_t i = dir.size() + 1; i < swapped.size(); i++) {
        char &c = swapped[i];
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')) c = static_cast<char>(c ^ 32), other_case = true;
        else if (static_cast<unsigned char>(c) >= 0x80) doubt = true;
    }
    doubt = doubt || (other_case && ::stat(swapped.c_str(), &other) == 0 && other.st_dev == st.st_dev &&
                      other.st_ino == st.st_ino);
    if (!doubt) return true;
#endif
    DIR *d = ::opendir(dir.c_str());
    if (!d) return false;
    bool there = false;
    while (dirent *e = ::readdir(d)) {
        if (name == e->d_name) {
            there = true;
            break;
        }
    }
    ::closedir(d);
    return there;
#endif
}

// The file that `rest`, the decoded segments after the handler's pattern,
// names in `location`, or "". Symbolic links are followed, as Spring does.
inline String find_file(const String &location, const std::vector<String> &rest) {
    if (rest.empty()) return String();
    String path = location;
    for (const String &segment : rest) {
        if (!safe_segment(segment)) return String();
        String dir = path.empty() || path.back() != '/' ? path : path.substr(0, path.size() - 1);
        if (!exact_name(dir.empty() ? String("/") : dir, segment)) return String();
        path = dir + "/" + segment;
    }
    return io::detail::info(path).file ? path : String();
}

// "file:/srv/media/", "file:media/", "file:///C:/media" or a plain path.
inline String location(const String &text) {
    String path = text;
    std::size_t colon = text.find(':');
    bool scheme = colon != String::npos && colon > 1 &&
                  text.find_first_of("/\\.") > colon; // not "C:", "./a:b"
    if (scheme) {
        String name = text.substr(0, colon);
        if (name != "file") {
            throw Panic("IllegalStateException: " + name + ": resource locations are not supported: '" + text +
                        "'; use file:");
        }
        path = text.substr(colon + 1);
        if (path.compare(0, 2, "//") == 0 && (path.size() == 2 || path[2] == '/')) path = path.substr(2);
#ifdef _WIN32
        if (path.size() > 2 && path[0] == '/' && path[2] == ':') path = path.substr(1);
#endif
    }
    if (path.empty() || path.find('\0') != String::npos) {
        throw Panic("IllegalArgumentException: Resource location must not be empty: '" + text + "'");
    }
    return io::Path(path).toAbsolutePath().get("location").coil_text();
}

} // namespace resources

// The application's resource handlers.
struct ResourceHandlers {
    std::vector<std::shared_ptr<ResourceMapping>> mappings;

    struct Found {
        const ResourceMapping *mapping = nullptr;
        std::vector<String> rest; // what the pattern's wildcards matched
    };

    // The handler with the most literal segments before its first wildcard.
    Found find(const String &path) const {
        Found out;
        std::size_t best = 0;
        for (const auto &m : mappings) {
            for (const String &pattern : m->patterns) {
                if (!detail::path_matches(pattern, path)) continue;
                std::size_t literal = 0;
                for (const String &s : detail::path_segments(pattern)) {
                    if (s.find_first_of("*?{") != String::npos) break;
                    literal++;
                }
                if (out.mapping && literal <= best) continue;
                best = literal;
                out.mapping = m.get();
                out.rest.clear();
                std::vector<String> segments = detail::path_segments(path);
                for (std::size_t i = literal; i < segments.size(); i++) {
                    out.rest.push_back(http::detail::url_decode(segments[i], false));
                }
                // "a.txt/" is no file, and no rule for "a.txt" matches it.
                if (path.back() == '/') out.rest.clear();
            }
        }
        return out;
    }
};

// coil.web.ResourceHandlerRegistration.
class ResourceHandlerRegistration : public Object {
public:
    static constexpr bool coil_handle = true;
    static constexpr const char *coil_qualified = "coil.web.ResourceHandlerRegistration";
    static constexpr const char *coil_simple = "ResourceHandlerRegistration";
    ResourceHandlerRegistration() = default;
    explicit ResourceHandlerRegistration(std::shared_ptr<ResourceMapping> m) : m_(std::move(m)) {}

    Nullable<ResourceHandlerRegistration> addResourceLocations(const Nullable<util::List<String>> &locations) {
        for (const auto &l : rt::need(locations, "Resource location must not be null").coil_items()) {
            m_->locations.push_back(resources::location(rt::need(l, "Resource location must not be null")));
        }
        return *this;
    }
    Nullable<ResourceHandlerRegistration> setCachePeriod(const Nullable<Int> &seconds) {
        m_->cache_period = rt::need(seconds, "cachePeriod must not be null");
        return *this;
    }

    String coil_str() const { return String(coil_qualified) + "@" + rt::hex(coil_hash()); }
    bool coil_eq(const ResourceHandlerRegistration &o) const { return m_ == o.m_; }
    Int coil_hash() const { return static_cast<Int>(reinterpret_cast<std::uintptr_t>(m_.get()) >> 4); }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<ResourceHandlerRegistration> &o) { return !o.is_null() && coil_eq(o.unchecked()); }

private:
    std::shared_ptr<ResourceMapping> m_;
};

// coil.web.ResourceHandlerRegistry: what addResourceHandlers() adds to.
class ResourceHandlerRegistry : public Object {
public:
    static constexpr bool coil_handle = true;
    static constexpr const char *coil_qualified = "coil.web.ResourceHandlerRegistry";
    static constexpr const char *coil_simple = "ResourceHandlerRegistry";
    ResourceHandlerRegistry() : s_(std::make_shared<ResourceHandlers>()) {}

    Nullable<ResourceHandlerRegistration> addResourceHandler(const Nullable<util::List<String>> &patterns) {
        auto m = std::make_shared<ResourceMapping>();
        for (const auto &p : rt::need(patterns, "pathPatterns must not be null").coil_items()) {
            String pattern = rt::need(p, "pathPatterns must not be null");
            if (pattern.empty() || pattern[0] != '/') pattern = "/" + pattern;
            m->patterns.push_back(pattern);
        }
        if (m->patterns.empty()) throw Panic("IllegalArgumentException: At least one path pattern is required");
        s_->mappings.push_back(m);
        return ResourceHandlerRegistration(m);
    }

    std::shared_ptr<const ResourceHandlers> coil_handlers() const { return s_; }

    String coil_str() const { return String(coil_qualified) + "@" + rt::hex(coil_hash()); }
    bool coil_eq(const ResourceHandlerRegistry &o) const { return s_ == o.s_; }
    Int coil_hash() const { return static_cast<Int>(reinterpret_cast<std::uintptr_t>(s_.get()) >> 4); }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<ResourceHandlerRegistry> &o) { return !o.is_null() && coil_eq(o.unchecked()); }

private:
    std::shared_ptr<ResourceHandlers> s_;
};

// coil.web.WebMvcConfigurer: a @Configuration that implements it adds global
// CORS mappings and resource handlers.
class WebMvcConfigurer : public virtual Poly {
public:
    virtual void addCorsMappings(Nullable<CorsRegistry>) {}
    virtual void addResourceHandlers(Nullable<ResourceHandlerRegistry>) {}
    WebMvcConfigurer *coil_clone() const override = 0;
};

} // namespace web

template <>
struct is_poly<web::WebMvcConfigurer> : std::true_type {};

} // namespace coil
