// The [logs] settings: where @Logger's lines go.
//
//   logs.console    print to standard output (default true)
//   logs.file       write to a file (default false)
//   logs.file-name  the file's name. %d is the date, %d{pattern} the date in a
//                   pattern of yyyy, yy, MM, dd, HH, mm and ss, %% a percent sign
//   logs.rotation   never, hourly, daily, weekly or monthly: when a new file starts
//   logs.retention  how long old files are kept: "12h", "30d", "8w" or "forever"
//
// Generated code includes this after <coil/runtime.hpp>, if the program has an
// @Application class or a [logs] section, and calls install() before main.
// The compiler checks the values in application.toml by the same rules
// (compiler/src/config.c); keep the two in step.
#pragma once

#include <coil/runtime.hpp>
#include <coil/boot/files.hpp>

namespace coil {
namespace boot {
namespace logs {

enum class Rotation { never, hourly, daily, weekly, monthly };

struct Settings {
    bool console = true;
    bool file = false;
    String name; // the file-name pattern
    Rotation rotation = Rotation::never;
    Int retention = 0; // seconds; 0 keeps every file

    bool operator==(const Settings &o) const {
        return console == o.console && file == o.file && name == o.name && rotation == o.rotation &&
               retention == o.retention;
    }
};

[[noreturn]] inline void invalid(const String &key, const String &value, const String &expected) {
    throw detail::fail("IllegalArgumentException", "Invalid value '" + value + "' for '" + key + "' (" + expected + ")");
}

inline Rotation parse_rotation(const String &value) {
    static const char *const names[] = {"never", "hourly", "daily", "weekly", "monthly"};
    String v = detail::lower(detail::trim(value));
    for (int i = 0; i < 5; i++) {
        if (v == names[i]) return static_cast<Rotation>(i);
    }
    invalid("logs.rotation", value, "expected never, hourly, daily, weekly or monthly");
}

// "30d", "30 days", or "30" (days).
inline Int parse_retention(const String &value) {
    String v = detail::lower(detail::trim(value));
    if (v == "forever") return 0;
    std::size_t i = 0;
    Int n = 0;
    while (i < v.size() && i < 6 && v[i] >= '0' && v[i] <= '9') n = n * 10 + (v[i++] - '0');
    String unit = detail::trim(v.substr(i));
    Int seconds = 0;
    if (unit == "h" || unit == "hour" || unit == "hours") seconds = 3600;
    if (unit.empty() || unit == "d" || unit == "day" || unit == "days") seconds = 86400;
    if (unit == "w" || unit == "week" || unit == "weeks") seconds = 7 * 86400;
    if (i == 0 || n == 0 || seconds == 0) {
        invalid("logs.retention", value, "expected a duration such as \"12h\", \"30d\" or \"8w\", or \"forever\"");
    }
    return n * seconds;
}

// What a bare %d stands for.
inline const char *default_date(Rotation r) {
    return r == Rotation::hourly ? "yyyy-MM-dd-HH" : r == Rotation::monthly ? "yyyy-MM" : "yyyy-MM-dd";
}

// The file name for a date. With `shape`, every digit of a date is '\1'
// instead: what the names of all files of this pattern look like. `letters`
// collects the date letters used.
inline String expand(const String &pattern, Rotation r, const std::tm &tm, bool shape, String *letters = nullptr) {
    static const char *const expected = "a date is %d or %d{...}, of yyyy, yy, MM, dd, HH, mm, ss and punctuation but ':'";
    String out;
    for (std::size_t i = 0; i < pattern.size(); i++) {
        if (pattern[i] != '%') {
            out += pattern[i];
            continue;
        }
        char c = ++i < pattern.size() ? pattern[i] : '\0';
        if (c == '%') {
            out += '%';
            continue;
        }
        if (c != 'd') invalid("logs.file-name", pattern, expected);
        String date = default_date(r);
        if (i + 1 < pattern.size() && pattern[i + 1] == '{') {
            std::size_t end = pattern.find('}', i);
            if (end == String::npos) invalid("logs.file-name", pattern, expected);
            date = pattern.substr(i + 2, end - i - 2);
            i = end;
        }
        for (std::size_t k = 0; k < date.size();) {
            char l = date[k];
            std::size_t n = 1;
            while (k + n < date.size() && date[k + n] == l) n++;
            bool letter = (l >= 'a' && l <= 'z') || (l >= 'A' && l <= 'Z');
            if (!letter) {
                if (l == ':' || l == '%' || l == '{') invalid("logs.file-name", pattern, expected);
                out.append(n, l);
                k += n;
                continue;
            }
            int v = 0;
            if (l == 'y' && (n == 2 || n == 4)) v = n == 4 ? tm.tm_year + 1900 : tm.tm_year % 100;
            else if (l == 'M' && n == 2) v = tm.tm_mon + 1;
            else if (l == 'd' && n == 2) v = tm.tm_mday;
            else if (l == 'H' && n == 2) v = tm.tm_hour;
            else if (l == 'm' && n == 2) v = tm.tm_min;
            else if (l == 's' && n == 2) v = tm.tm_sec;
            else invalid("logs.file-name", pattern, expected);
            if (letters) *letters += l;
            String digits = std::to_string(v);
            if (shape) out.append(n, '\1');
            else out += (digits.size() < n ? String(n - digits.size(), '0') : String()) + digits;
            k += n;
        }
    }
    return out;
}

// Every period needs a name of its own.
inline void check_name(const Settings &s) {
    String letters;
    String name = expand(s.name, s.rotation, std::tm{}, false, &letters);
    if (name.empty() || name.back() == '/' || name.back() == '\\') {
        invalid("logs.file-name", s.name, "expected the name of a file");
    }
    const char *need = s.rotation == Rotation::never     ? ""
                       : s.rotation == Rotation::hourly  ? "yMdH"
                       : s.rotation == Rotation::monthly ? "yM"
                                                         : "yMd";
    for (const char *c = need; *c; c++) {
        if (letters.find(*c) == String::npos) {
            invalid("logs.file-name", s.name, String("this rotation needs %d or %d{") + default_date(s.rotation) +
                                                  "} in the name, so that each file gets its own");
        }
    }
}

inline Settings read_settings(const detail::State &s) {
    Settings out;
    auto flag = [&s](const char *key, bool def) {
        Nullable<String> v = s.property(key);
        if (v.is_null()) return def;
        Nullable<Boolean> b;
        try {
            b = detail::to_boolean(v.unchecked());
        } catch (const Panic &) {
        }
        if (b.is_null()) invalid(key, v.unchecked(), "expected true or false");
        return static_cast<bool>(b.unchecked());
    };
    out.console = flag("logs.console", true);
    out.file = flag("logs.file", false);
    out.name = detail::trim(s.property_or("logs.file-name", ""));
    String rotation = s.property_or("logs.rotation", "");
    if (!rotation.empty()) out.rotation = parse_rotation(rotation);
    // A name without a date is one file.
    else if (out.name.empty() || out.name.find("%d") != String::npos) out.rotation = Rotation::daily;
    if (out.name.empty()) {
        out.name = "logs/" + s.property_or("coil.application.name", "application") +
                   (out.rotation == Rotation::never ? ".log" : ".%d.log");
    }
    out.retention = parse_retention(s.property_or("logs.retention", "forever"));
    check_name(out);
    return out;
}

// The start of the period that holds `now`, as local date and time.
inline std::tm period_start(Rotation r, std::time_t now) {
    std::tm tm{};
    rt::local_time(now, tm);
    if (r == Rotation::never) return tm;
    if (r == Rotation::weekly) { // Monday. At noon, so that no clock change matters
        tm.tm_mday -= (tm.tm_wday + 6) % 7;
        tm.tm_hour = 12;
        tm.tm_isdst = -1;
        std::time_t monday = std::mktime(&tm);
        rt::local_time(monday, tm);
    }
    if (r == Rotation::monthly) tm.tm_mday = 1;
    if (r != Rotation::hourly) tm.tm_hour = 0;
    tm.tm_min = tm.tm_sec = 0;
    return tm;
}

// Writes the lines. One per program: applications share it, like the levels.
class Sink {
public:
    // Applies new settings. With `open`, also opens the file, so that a wrong
    // path stops the program; otherwise the first line does.
    void configure(const Settings &s, bool open, std::time_t now) {
        std::lock_guard<std::mutex> lk(m_);
        if (!(configured_ && s == s_)) {
            close_file();
            s_ = s;
            configured_ = true;
            started_ = now;
            base_ = s.file ? files::working_dir() : String();
            checked_ = -1;
            warned_ = false;
        }
        if (!open || !s_.file || f_) return;
        String error = update(now);
        if (!error.empty()) throw detail::fail("IllegalStateException", error);
    }

    void write(const String &line, std::time_t now) {
        std::lock_guard<std::mutex> lk(m_);
        if (s_.file && now != checked_) {
            checked_ = now;
            String error = update(now);
            if (!error.empty()) warn(error);
        }
        bool written = false;
        if (f_) {
            written = std::fwrite(line.data(), 1, line.size(), f_) == line.size() && std::fflush(f_) == 0;
            if (!written) {
                std::clearerr(f_);
                warn("Cannot write to log file '" + name_ + "': " + std::strerror(errno));
            }
        }
        // A line that can't go to the file is not lost.
        if (s_.console || (s_.file && !written)) {
            std::fwrite(line.data(), 1, line.size(), stdout);
            std::fflush(stdout);
        }
    }

private:
    void close_file() {
        if (f_) std::fclose(f_);
        f_ = nullptr;
        name_.clear();
    }

    void warn(const String &message) {
        if (warned_) return;
        warned_ = true;
        std::fprintf(stderr, "coil: %s\n", message.c_str());
    }

    // Opens the file for `now`, if that isn't the open one. Returns the error;
    // then the previous file stays in use.
    String update(std::time_t now) {
        std::tm tm = period_start(s_.rotation, s_.rotation == Rotation::never ? started_ : now);
        String name = expand(s_.name, s_.rotation, tm, false);
        if (f_ && name == name_) return "";
        String path = files::resolve(base_, name);
        int dir_error = files::make_parents(path);
        std::FILE *f = files::open_append(path);
        if (!f) return "Cannot open log file '" + path + "': " + std::strerror(dir_error ? dir_error : errno);
        close_file();
        f_ = f;
        name_ = name;
        warned_ = false;
        if (s_.retention) remove_old(path, tm);
        return "";
    }

    // Deletes the files whose names fit the pattern and that were last written
    // longer ago than the retention period.
    void remove_old(const String &active, const std::tm &tm) {
        String shape = files::resolve(base_, expand(s_.name, s_.rotation, tm, true));
        std::size_t date = shape.find('\1');
        if (date == String::npos) return; // one name, the active one
        std::size_t slash = shape.rfind('/', date);
        std::time_t cutoff = std::time(nullptr) - static_cast<std::time_t>(s_.retention);
        remove_in(shape.substr(0, slash), shape.substr(slash + 1), active, cutoff);
    }

    static bool fits(const String &name, const String &shape) {
        if (name.size() != shape.size()) return false;
        for (std::size_t i = 0; i < name.size(); i++) {
            if (shape[i] == '\1' ? name[i] < '0' || name[i] > '9' : name[i] != shape[i]) return false;
        }
        return true;
    }

    // `shape` is the rest of the path, below `dir`.
    static bool remove_in(const String &dir, const String &shape, const String &active, std::time_t cutoff) {
        std::size_t slash = shape.find('/');
        String part = shape.substr(0, slash);
        bool removed = false;
        for (const String &name : files::list(dir)) {
            if (!fits(name, part)) continue;
            String path = dir + "/" + name;
            files::Info info = files::info(path);
            if (slash == String::npos) {
                if (info.file && path != active && info.written < cutoff) removed = files::remove_file(path) || removed;
            } else if (info.dir && remove_in(path, shape.substr(slash + 1), active, cutoff)) {
                removed = true;
                // A directory named by date goes when its last file does.
                if (part.find('\1') != String::npos) files::remove_empty_dir(path);
            }
        }
        return removed;
    }

    std::mutex m_;
    Settings s_;
    bool configured_ = false;
    String base_;              // the working directory when the settings were applied
    std::FILE *f_ = nullptr;   // the open file
    String name_;              // and its name, as expanded
    std::time_t started_ = 0;  // names the file when there is no rotation
    std::time_t checked_ = -1; // the second for which f_ is known to be right
    bool warned_ = false;
};

// Never destroyed: threads may log while the process exits.
inline Sink &sink() {
    static Sink *s = new Sink;
    return *s;
}

inline void write_line(const String &line, std::time_t now) { sink().write(line, now); }

// CoilApplication.run: again, as its arguments can change the settings.
inline void apply(const detail::State &s) { sink().configure(read_settings(s), true, std::time(nullptr)); }

// Before main. In a program with applications, run() opens the file.
inline void install(bool has_application) {
    detail::State s;
    s.info = &app_info();
    try {
        detail::load_config(s);
    } catch (const Panic &) {
        if (!has_application) throw;
        s.sources.clear(); // run() reports it, to the log of what is compiled in
        detail::read_place(s, detail::config_place("classpath:/"), "", s.sources);
    }
    sink().configure(read_settings(s), !has_application, std::time(nullptr));
    rt::log_writer() = &write_line;
    detail::apply_logs() = &apply;
}

} // namespace logs
} // namespace boot
} // namespace coil
