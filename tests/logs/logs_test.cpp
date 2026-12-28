// [logs]: file names, rotation and retention, with made-up times.
// Run in an empty directory.
#include <coil/runtime.hpp>
#include <coil/boot/logs.hpp>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>

using namespace coil;
using namespace coil::boot;
using logs::Rotation;
namespace fs = std::filesystem;

const AppInfo &coil::boot::app_info() {
    static const AppInfo info{"shop", "", "0", {{"coil.application.name", "shop"}}};
    return info;
}

static int failures = 0;
#define CHECK_EQ(a, b)                                                                        \
    do {                                                                                      \
        auto va = (a);                                                                        \
        decltype(va) vb = (b);                                                                \
        if (!(va == vb)) {                                                                    \
            ++failures;                                                                       \
            std::cout << __FILE__ << ":" << __LINE__ << ": " << va << " != " << vb << "\n";   \
        }                                                                                     \
    } while (0)

static std::time_t at(int y, int mo, int d, int h = 0, int mi = 0, int s = 0) {
    std::tm tm{};
    tm.tm_year = y - 1900;
    tm.tm_mon = mo - 1;
    tm.tm_mday = d;
    tm.tm_hour = h;
    tm.tm_min = mi;
    tm.tm_sec = s;
    tm.tm_isdst = -1;
    return std::mktime(&tm);
}

static String name_at(const String &pattern, Rotation r, std::time_t t) {
    return logs::expand(pattern, r, logs::period_start(r, t), false);
}

static String read(const String &file) {
    std::ifstream in(fs::u8path(file), std::ios::binary);
    if (!in) return "<none>";
    std::stringstream s;
    s << in.rdbuf();
    return s.str();
}

using Args = std::vector<std::pair<String, String>>;
static logs::Settings settings(const Args &args) {
    detail::State s;
    s.info = &app_info();
    s.args = args;
    detail::load_config(s);
    return logs::read_settings(s);
}

static String error(const Args &args) {
    try {
        settings(args);
    } catch (const Panic &e) {
        return e.what();
    }
    return "ok";
}

static void touch(const String &file, int days_ago) {
    fs::path p = fs::u8path(file);
    if (p.has_parent_path()) fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << "old\n";
    fs::last_write_time(p, fs::file_time_type::clock::now() - std::chrono::hours(24 * days_ago));
}

int main() {
    // Names.
    std::time_t t = at(2026, 3, 4, 15, 6, 7); // a Wednesday
    CHECK_EQ(name_at("a.%d.log", Rotation::hourly, t), "a.2026-03-04-15.log");
    CHECK_EQ(name_at("a.%d.log", Rotation::daily, t), "a.2026-03-04.log");
    CHECK_EQ(name_at("a.%d.log", Rotation::weekly, t), "a.2026-03-02.log");
    CHECK_EQ(name_at("a.%d.log", Rotation::weekly, at(2026, 3, 1, 23, 59, 59)), "a.2026-02-23.log"); // a Sunday
    CHECK_EQ(name_at("a.%d.log", Rotation::weekly, at(2026, 1, 1)), "a.2025-12-29.log");
    CHECK_EQ(name_at("a.%d.log", Rotation::monthly, t), "a.2026-03.log");
    CHECK_EQ(name_at("%d{yy/MM}/100%%-%d{dd_HHmmss}", Rotation::never, t), "26/03/100%-04_150607");
    CHECK_EQ(name_at("%d{yyyyMMdd HHmm}", Rotation::daily, t), "20260304 0000");

    // Settings.
    CHECK_EQ(settings({}).name, "logs/shop.%d.log");
    CHECK_EQ(settings({{"logs.rotation", "never"}}).name, "logs/shop.log");
    CHECK_EQ(settings({{"logs.file-name", "x.log"}}).rotation == Rotation::never, true);
    CHECK_EQ(settings({{"logs.file-name", "x%d.log"}}).rotation == Rotation::daily, true);
    CHECK_EQ(settings({{"logs.retention", "12h"}}).retention, 12 * 3600);
    CHECK_EQ(settings({{"logs.retention", "30"}}).retention, 30 * 86400);
    CHECK_EQ(settings({{"logs.retention", "2 Weeks"}}).retention, 14 * 86400);
    CHECK_EQ(settings({{"logs.retention", "forever"}}).retention, 0);
    for (const char *bad : {"0d", "d", "5m", "-1d", "1234567d", ""}) {
        CHECK_EQ(error({{"logs.retention", bad}}).find("Invalid value"), 26u);
    }
    for (const char *bad : {"%x", "%", "%d{yyyy", "%d{HH:mm}", "%d{yyy}", "%d{'T'}", "dir/"}) {
        CHECK_EQ(error({{"logs.rotation", "never"}, {"logs.file-name", bad}}).find("Invalid value"), 26u);
    }
    for (const char *r : {"hourly", "daily", "weekly"}) {
        CHECK_EQ(error({{"logs.rotation", r}, {"logs.file-name", "%d{yyyy-MM}.log"}}).find("Invalid value"), 26u);
    }
    CHECK_EQ(error({{"logs.rotation", "monthly"}, {"logs.file-name", "%d{yyyy}/%d{MM}.log"}}), "ok");

    // Rotation, and appending to a file that exists.
    logs::Sink &sink = logs::sink();
    logs::Settings s = settings({{"logs.console", "false"}, {"logs.file", "true"}, {"logs.file-name", "r/\xC3\xA9-%d.log"}});
    sink.configure(s, true, at(2026, 3, 4, 23, 59, 58));
    sink.write("one\n", at(2026, 3, 4, 23, 59, 58));
    sink.write("two\n", at(2026, 3, 4, 23, 59, 59));
    sink.write("three\n", at(2026, 3, 5));
    sink.write("four\n", at(2026, 3, 7, 12));
    sink.write("back\n", at(2026, 3, 5, 1));
    CHECK_EQ(read("r/\xC3\xA9-2026-03-04.log"), "one\ntwo\n");
    CHECK_EQ(read("r/\xC3\xA9-2026-03-05.log"), "three\nback\n");
    CHECK_EQ(read("r/\xC3\xA9-2026-03-07.log"), "four\n");

    // Retention: only files that fit the pattern and are old enough go.
    touch("k/app.2026-01-01.log", 40);
    touch("k/app.2026-02-01.log", 31);
    touch("k/app.2026-03-01.log", 29);
    touch("k/app.2026-03-05.log", 99); // the one about to be opened
    touch("k/app.latest.log", 99);
    touch("k/app.2026-01-01.log.gz", 99);
    touch("k/other.2026-01-01.log", 99);
    touch("k/app.2026-01-02.log/keep", 99); // a directory
    s = settings({{"logs.file", "true"}, {"logs.console", "false"}, {"logs.file-name", "k/app.%d.log"}, {"logs.retention", "30d"}});
    sink.configure(s, true, at(2026, 3, 5));
    sink.write("new\n", at(2026, 3, 5));
    CHECK_EQ(read("k/app.2026-01-01.log"), "<none>");
    CHECK_EQ(read("k/app.2026-02-01.log"), "<none>");
    CHECK_EQ(read("k/app.2026-03-01.log"), "old\n");
    CHECK_EQ(read("k/app.2026-03-05.log"), "old\nnew\n");
    CHECK_EQ(read("k/app.latest.log"), "old\n");
    CHECK_EQ(read("k/app.2026-01-01.log.gz"), "old\n");
    CHECK_EQ(read("k/other.2026-01-01.log"), "old\n");
    CHECK_EQ(read("k/app.2026-01-02.log/keep"), "old\n");
    touch("k/app.2026-01-03.log", 40); // also when a new file starts
    sink.write("next\n", at(2026, 3, 6));
    CHECK_EQ(read("k/app.2026-01-03.log"), "<none>");

    // Directories named by date go with their last file.
    touch("d/2026-01/01.log", 40);
    touch("d/2026-02/01.log", 40);
    touch("d/2026-02/notes.txt", 40);
    s.name = "d/%d{yyyy-MM}/%d{dd}.log";
    sink.configure(s, true, at(2026, 3, 5));
    CHECK_EQ(fs::exists("d/2026-01"), false);
    CHECK_EQ(fs::exists("d/2026-02/01.log"), false);
    CHECK_EQ(fs::exists("d/2026-02/notes.txt"), true);
    CHECK_EQ(fs::exists("d/2026-03/05.log"), true);

    // Separators and "." don't hide the open file from retention.
    touch("e/2026-03/05.log", 40);
    touch("e/2026-02/05.log", 40);
    s.name = "./e//%d{yyyy-MM}/.//%d{dd}.log";
    sink.configure(s, true, at(2026, 3, 5));
    CHECK_EQ(fs::exists("e/2026-03/05.log"), true);
    CHECK_EQ(fs::exists("e/2026-02"), false);

    // An absolute path outside ASCII.
    touch("\xC3\xA9/a.2026-01-01.log", 40);
    s.name = fs::current_path().u8string() + "/\xC3\xA9/a.%d.log";
    sink.configure(s, true, at(2026, 3, 5));
    sink.write("abs\n", at(2026, 3, 5));
    CHECK_EQ(read("\xC3\xA9/a.2026-03-05.log"), "abs\n");
    CHECK_EQ(fs::exists(fs::u8path("\xC3\xA9/a.2026-01-01.log")), false);

    // A path that can't be opened stops the start.
    s.name = "k/app.latest.log/x.log";
    s.rotation = Rotation::never;
    String message;
    try {
        sink.configure(s, true, t);
    } catch (const Panic &e) {
        message = e.what();
    }
    CHECK_EQ(message.find("IllegalStateException: Cannot open log file"), 0u);

    if (failures) std::cout << failures << " failed\n";
    return failures != 0;
}
