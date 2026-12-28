// @ConfigurationProperties: fills an object's fields from the settings under
// a prefix, as Spring Boot's Binder does. Names match loosely: maxSize is
// max-size, maxSize or max_size in a file, and MAX_SIZE or MAXSIZE in the
// environment. Included by programs that have such classes.
#pragma once

#include <coil/boot/boot.hpp>

#ifdef _WIN32
#include <stdlib.h>
#else
extern char **environ;
#endif

namespace coil {
namespace boot {

namespace detail {

// Classes that @ConfigurationProperties reach have a coil_bind(), generated.
template <class T, class = void>
struct has_bind : std::false_type {};
template <class T>
struct has_bind<T, std::void_t<decltype(&T::coil_bind_new)>> : std::true_type {};

inline void convert(const String &s, Nullable<util::Duration> &out) {
    String t = trim(s);
    if (t.empty()) out = null;
    else if (t[0] == 'P' || t[0] == 'p' || t[0] == '-' || t[0] == '+') out = util::Duration::parse(Nullable<String>(t));
    else out = util::Duration::ofMillis(Int(parse_interval(t).count()));
}

// "Mail.max-Size" -> "mail.maxsize"
inline String uniform(const String &key) {
    String out;
    for (char c : lower(key)) {
        if (c != '-' && c != '_') out += c;
    }
    return out;
}

} // namespace detail

class Binder {
public:
    Binder(const detail::State &s, String prefix, String bean)
        : s_(s), prefix_(std::move(prefix)), bean_(std::move(bean)) {}

    // The property `name` ("max-size") of the object that is being filled.
    // Without a setting, the field keeps its value.
    template <class T>
    void bind(const char *name, Nullable<T> &slot) {
        bind_key(prefix_ + "." + name, slot);
    }

    // The whole of a bean: its constraints are checked if it is @Validated.
    template <class T>
    void check(const char *type, T &object) {
        validation::Walk w("");
        object.coil_validate(w);
        if (w.errors.empty()) return;
        String why;
        for (auto &e : w.errors) {
            why += (why.empty() ? "" : ", ") + prefix_ + "." + e.getField().unchecked() + ": " + e.getDefaultMessage().unchecked();
        }
        throw error(String("Could not bind properties to '") + type + "': " + why);
    }

private:
    using Props = std::vector<std::pair<String, String>>;
    static constexpr const Props *environment = nullptr;

    // Where settings come from, highest precedence first; null: the environment.
    std::vector<const Props *> layers() const {
        std::vector<const Props *> out{&s_.test_props, &s_.args, environment};
        for (const auto &source : s_.sources) out.push_back(&source.props);
        return out;
    }
    static std::vector<String> variables() {
        std::vector<String> out;
#ifdef _WIN32
        char **e = _environ;
#else
        char **e = environ;
#endif
        for (; e && *e; e++) out.push_back(String(*e, std::strcspn(*e, "=")));
        return out;
    }
    // "a.max-size[0]" -> "A_MAXSIZE_0"
    static String variable(const String &key, bool dashes) {
        String out;
        for (char c : key) {
            if (c == '.' || c == '[' || (dashes && c == '-')) out += '_';
            else if (c != ']' && c != '-') out += c;
        }
        return detail::upper(out);
    }
    static bool get(const Props *layer, const String &key, String &out) {
        if (layer == environment) return detail::env_lookup(key, out);
        const String want = detail::uniform(key);
        for (const auto &p : *layer) {
            if (detail::uniform(p.first) == want) {
                out = p.second;
                return true;
            }
        }
        return false;
    }
    // The rest of a key below `parent`: "b.c" for a.b.c below a.
    static bool below(const String &key, const String &parent, String &rest) {
        std::size_t n = 0;
        const String want = detail::uniform(parent);
        String seen;
        for (; n < key.size() && seen.size() < want.size(); n++) seen += detail::uniform(String(1, key[n]));
        if (seen != want || n >= key.size() || (key[n] != '.' && key[n] != '[')) return false;
        rest = key.substr(key[n] == '.' ? n + 1 : n);
        return true;
    }
    static bool any_below(const Props *layer, const String &parent) {
        if (layer == environment) {
            for (const String &v : variables()) {
                for (bool dashes : {false, true}) {
                    const String start = variable(parent, dashes) + "_";
                    if (detail::upper(v).compare(0, start.size(), start) == 0) return true;
                }
            }
            return false;
        }
        String rest;
        for (const auto &p : *layer) {
            if (below(p.first, parent, rest)) return true;
        }
        return false;
    }

    String resolved(const String &key, const String &text) const {
        try {
            std::vector<String> visiting{key};
            return s_.resolve(text, true, visiting);
        } catch (const Panic &e) {
            throw error("Failed to bind properties under '" + key + "': " + e.what());
        }
    }
    template <class T>
    void convert(const String &key, const String &text, Nullable<T> &slot) const {
        const String value = resolved(key, text);
        try {
            detail::convert(value, slot);
        } catch (const Panic &e) {
            throw error("Failed to bind properties under '" + key + "' to " + rt::class_name_of<T>() + ": Failed to convert value \"" +
                        value + "\"; " + e.what());
        }
    }

    template <class T>
    void bind_key(const String &key, Nullable<T> &slot) {
        if constexpr (detail::has_bind<T>::value) {
            bool any = false;
            for (const Props *layer : layers()) any = any || any_below(layer, key);
            if (!any) return;
            const String before = prefix_;
            prefix_ = key;
            if constexpr (T::coil_binds_new) {
                slot = T::coil_bind_new(*this);
            } else {
                if (slot.is_null()) slot = T::coil_bind_new(*this);
                else slot.get("").coil_bind(*this);
            }
            prefix_ = before;
        } else {
            String text;
            for (const Props *layer : layers()) {
                if (!get(layer, key, text)) continue;
                convert(key, text, slot);
                return;
            }
        }
    }

    // A list is of one source: they don't merge.
    template <class C, class E>
    void bind_items(const String &key, Nullable<C> &slot) {
        for (const Props *layer : layers()) {
            String text;
            const String first = key + "[0]";
            if (get(layer, first, text) || any_below(layer, first)) {
                C out;
                for (std::size_t i = 0;; i++) {
                    const String at = key + "[" + std::to_string(i) + "]";
                    if (!get(layer, at, text) && !any_below(layer, at)) break;
                    Nullable<E> item;
                    bind_key(at, item);
                    out.add(item);
                }
                slot = out;
                return;
            }
            if (!get(layer, key, text)) continue;
            if (detail::trim(text).empty()) { /* servers = [] */
                slot = C();
                return;
            }
            if constexpr (!detail::has_bind<E>::value) {
                C out;
                for (const String &part : detail::split_list(resolved(key, text), ',')) {
                    Nullable<E> item;
                    convert(key, part, item);
                    out.add(item);
                }
                slot = out;
                return;
            }
        }
    }
    template <class E>
    void bind_key(const String &key, Nullable<util::List<E>> &slot) {
        bind_items<util::List<E>, E>(key, slot);
    }
    template <class E>
    void bind_key(const String &key, Nullable<util::Set<E>> &slot) {
        bind_items<util::Set<E>, E>(key, slot);
    }

    // A map has the keys of every source.
    template <class V>
    void bind_key(const String &key, Nullable<util::Map<String, V>> &slot) {
        std::vector<String> names;
        auto note = [&names](const String &name) {
            if (!name.empty() && std::find(names.begin(), names.end(), name) == names.end()) names.push_back(name);
        };
        const std::vector<const Props *> all = layers();
        for (std::size_t i = all.size(); i-- > 0;) {
            if (all[i] == environment) continue;
            for (const auto &p : *all[i]) {
                String rest;
                if (below(p.first, key, rest) && rest[0] != '[') note(entry<V>(rest, '.'));
            }
        }
        const std::size_t known = names.size();
        for (const String &v : variables()) {
            const String start = variable(key, false) + "_";
            if (detail::upper(v).compare(0, start.size(), start) != 0) continue;
            String rest = detail::lower(v.substr(start.size()));
            if (detail::has_bind<V>::value) rest = rest.substr(0, rest.find('_'));
            bool taken = false;
            for (std::size_t i = 0; i < known; i++) {
                for (bool dashes : {false, true}) {
                    const String have = detail::lower(variable(names[i], dashes));
                    taken = taken || rest == have || rest.compare(0, have.size() + 1, have + "_") == 0;
                }
            }
            if (!taken) note(rest);
        }
        if (names.empty()) return;
        util::Map<String, V> out = slot.is_null() ? util::Map<String, V>() : slot.unchecked();
        for (const String &name : names) {
            Nullable<V> item;
            bind_key(key + "." + name, item);
            out.put(Nullable<String>(name), item);
        }
        slot = out;
    }
    // Of "eu.host" below a map: "eu" if its values are objects, else all of it.
    template <class V>
    static String entry(const String &rest, char dot) {
        std::size_t end = detail::has_bind<V>::value ? rest.find(dot) : rest.find('[');
        return rest.substr(0, end);
    }

    detail::InjectionError error(const String &why) const {
        return detail::InjectionError(detail::fail("ConfigurationPropertiesBindException",
                                                   "Error creating bean with name '" + bean_ + "': " + why));
    }

    const detail::State &s_;
    String prefix_, bean_;
};

} // namespace boot
} // namespace coil
