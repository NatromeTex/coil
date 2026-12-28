// Configuration files: the settings compiled into the program, and the
// application.toml files it finds when it starts (Spring Boot's config data).
// Included by <coil/boot/boot.hpp>.
#pragma once

#include <coil/boot/profile.h>
#include <coil/runtime.hpp>

#include <algorithm>
#include <cstdio>
#include <set>
#include <sys/stat.h>

namespace coil {
namespace boot {

struct Property {
    const char *key;
    const char *value;
};

// An application-<profile>.toml, compiled in.
struct ProfileProperties {
    const char *profile;
    std::vector<Property> props;
};

struct AppInfo {
    const char *name;         // the project's name (coil.application.name)
    const char *version;      // "" when application.toml has none
    const char *coil_version; // for the banner
    std::vector<Property> props;
    std::vector<ProfileProperties> profiles = {};
};

// Defined by the generated code of a program with an @Application class or a
// [logs] section.
const AppInfo &app_info();

namespace detail {

// The settings of one file. `profile`: it is that profile's.
struct Source {
    String origin;
    String profile;
    std::vector<std::pair<String, String>> props;

    const String *find(const String &key) const {
        for (const auto &p : props) {
            if (p.first == key) return &p.second;
        }
        return nullptr;
    }
};

// Reads the TOML that the compiler's config.c does, with its rules: tables,
// arrays of tables, dotted and quoted keys, and strings, numbers, booleans
// and one-line arrays.
class TomlReader {
public:
    TomlReader(const String &path, const String &text) : path_(path), text_(text) {}

    std::vector<std::pair<String, String>> read() {
        if (text_.compare(0, 3, "\xEF\xBB\xBF") == 0) at_ = 3;
        while (at_ < text_.size()) {
            std::size_t next = std::min(text_.find('\n', at_), text_.size());
            end_ = next > at_ && text_[next - 1] == '\r' ? next - 1 : next;
            line_++;
            read_line();
            at_ = next + 1;
        }
        return std::move(props_);
    }

private:
    [[noreturn]] void bad(const String &why) const {
        throw fail("InvalidConfigDataException", path_ + ":" + std::to_string(line_) + ": " + why);
    }
    bool more() const { return at_ < end_; }
    char peek() const { return more() ? text_[at_] : '\0'; }
    void blank() {
        while (peek() == ' ' || peek() == '\t') at_++;
    }
    static bool bare(char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || digit(c) || c == '_' || c == '-';
    }
    static bool digit(char c) { return c >= '0' && c <= '9'; }
    void finish_line() {
        blank();
        if (more() && peek() != '#') bad("unexpected text after value");
    }

    void read_line() {
        blank();
        if (!more() || peek() == '#') return;
        if (peek() == '[') {
            bool array = text_.compare(at_, 2, "[[") == 0;
            at_ += array ? 2 : 1;
            blank();
            std::size_t start = at_;
            while (bare(peek()) || peek() == '.') at_++;
            section_ = text_.substr(start, at_ - start);
            blank();
            if (section_.empty() || text_.compare(at_, array ? 2 : 1, array ? "]]" : "]") != 0) bad("malformed table header");
            at_ += array ? 2 : 1;
            if (array) section_ += "[" + std::to_string(count(section_)) + "]";
            finish_line();
            return;
        }
        String key = section_.empty() ? "" : section_ + ".";
        for (;;) {
            blank();
            if (peek() == '"' || peek() == '\'') {
                key += string();
            } else {
                std::size_t start = at_;
                while (bare(peek())) at_++;
                if (at_ == start) bad("expected a key");
                key.append(text_, start, at_ - start);
            }
            blank();
            if (peek() != '.') break;
            key += '.';
            at_++;
        }
        if (peek() != '=') bad("expected '=' after key '" + key + "'");
        at_++;
        blank();
        if (!seen_.insert(key).second) bad("duplicate key '" + key + "'");
        if (peek() != '[') {
            String value = scalar(false);
            finish_line();
            add(key, value);
            return;
        }
        at_++;
        std::vector<String> items;
        for (blank(); peek() != ']'; blank()) {
            if (!more()) bad("unterminated array (multi-line arrays are not supported)");
            items.push_back(scalar(true));
            blank();
            if (peek() == ',') at_++;
            else if (more() && peek() != ']') bad("expected ',' or ']' in array");
        }
        at_++;
        finish_line();
        String joined;
        for (std::size_t i = 0; i < items.size(); i++) joined += (i ? "," : "") + items[i];
        add(key, joined);
        for (std::size_t i = 0; i < items.size(); i++) add(key + "[" + std::to_string(i) + "]", items[i]);
    }

    // The program's name, version and compiler settings are the project's.
    void add(const String &key, const String &value) {
        if (key.find('.') == String::npos || key.compare(0, 9, "compiler.") == 0) return;
        props_.emplace_back(key, value);
    }

    std::size_t count(const String &table) {
        for (auto &t : tables_) {
            if (t.first == table) return ++t.second;
        }
        tables_.emplace_back(table, 0);
        return 0;
    }

    String string() {
        char q = peek();
        if (text_.compare(at_, 3, String(3, q)) == 0) bad("multi-line strings are not supported");
        String out;
        for (at_++; more() && peek() != q; at_++) {
            char c = peek();
            if (q == '"' && c == '\\') {
                at_++;
                c = peek();
                if (c == 'n') c = '\n';
                else if (c == 't') c = '\t';
                else if (c != '"' && c != '\\') bad("unsupported escape in string");
            }
            out += c;
        }
        if (!more()) bad("unterminated string");
        at_++;
        return out;
    }

    String scalar(bool in_array) {
        if (peek() == '"' || peek() == '\'') return string();
        if (peek() == '[') bad("nested arrays are not supported");
        if (peek() == '{') bad("inline tables are not supported");
        std::size_t start = at_;
        while (more() && !std::strchr(" \t#", peek()) && !(in_array && (peek() == ',' || peek() == ']'))) at_++;
        String raw = text_.substr(start, at_ - start);
        if (raw.empty()) bad("expected a value");
        if (raw == "true" || raw == "false") return raw;
        String out;
        std::size_t i = raw[0] == '+' || raw[0] == '-' ? 1 : 0;
        if (raw[0] == '-') out = "-";
        bool any = false, fraction = false, exponent = false;
        for (; i < raw.size(); i++) {
            char c = raw[i], next = i + 1 < raw.size() ? raw[i + 1] : '\0';
            if (digit(c)) {
                any = true;
            } else if (c == '_' && any && digit(next)) {
                continue;
            } else if (c == '.' && any && !fraction && !exponent && digit(next)) {
                fraction = true;
            } else if ((c == 'e' || c == 'E') && any && !exponent && next) {
                exponent = true;
                if (next == '-' || next == '+') {
                    out += c;
                    c = next;
                    if (++i + 1 >= raw.size()) bad("unsupported value '" + raw + "'");
                    if (c == '+') continue;
                }
            } else {
                bad("unsupported value '" + raw + "'");
            }
            out += c;
        }
        if (!any) bad("unsupported value '" + raw + "'");
        return out;
    }

    const String &path_, &text_;
    std::size_t at_ = 0, end_ = 0, line_ = 0;
    String section_;
    std::vector<std::pair<String, std::size_t>> tables_;
    std::set<String> seen_;
    std::vector<std::pair<String, String>> props_;
};

inline bool is_directory(const String &path) {
    struct stat st;
    return stat(path.c_str(), &st) == 0 && (st.st_mode & S_IFMT) == S_IFDIR;
}

// False if there is no such file. One that can't be read is an error.
inline bool read_config(const String &path, const String &profile, std::vector<Source> &out) {
    struct stat st;
    if (stat(path.c_str(), &st) != 0 || (st.st_mode & S_IFMT) == S_IFDIR) return false;
    std::FILE *f = std::fopen(path.c_str(), "rb");
    if (!f) throw fail("InvalidConfigDataException", "cannot read '" + path + "'");
    String text;
    char buf[4096];
    for (std::size_t n; (n = std::fread(buf, 1, sizeof buf, f)) > 0;) text.append(buf, n);
    std::fclose(f);
    Source s{path, profile, {}};
    s.props = TomlReader(path, text).read();
    out.push_back(std::move(s));
    return true;
}

inline std::vector<String> split_list(const String &text, char by) {
    std::vector<String> out;
    for (std::size_t i = 0; i <= text.size();) {
        std::size_t end = std::min(text.find(by, i), text.size());
        String item = trim(text.substr(i, end - i));
        if (!item.empty()) out.push_back(item);
        i = end + 1;
    }
    return out;
}

} // namespace detail
} // namespace boot
} // namespace coil
