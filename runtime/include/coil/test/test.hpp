// coil.test: assertions, and what `coil test` runs (JUnit). The generated
// main() describes each test class as a Suite.
#pragma once

#include <coil/runtime.hpp>
#include <coil/test/mock.hpp>

#include <chrono>
#include <exception>

namespace coil {
namespace test {

// ---- Where a test is ------------------------------------------------------------

struct Place {
    const char *file = nullptr;
    unsigned line = 0;
};
struct Whereabouts {
    Place now, failed; // failed: where an exception left the deepest method of the tests
};
inline Whereabouts &whereabouts() {
    static thread_local Whereabouts w;
    return w;
}
// Before each statement of a file under test/.
inline void at(const char *file, unsigned line) {
    Whereabouts &w = whereabouts();
    w.now = {file, line};
    w.failed = {};
}
// In each method there.
class Frame {
public:
    Frame() : before_(whereabouts().now), throwing_(std::uncaught_exceptions()) {}
    ~Frame() {
        Whereabouts &w = whereabouts();
        if (std::uncaught_exceptions() > throwing_ && !w.failed.file) w.failed = w.now;
        w.now = before_;
    }
    Frame(const Frame &) = delete;
    Frame &operator=(const Frame &) = delete;

private:
    Place before_;
    int throwing_;
};

// ---- Assertions -----------------------------------------------------------------

class Executable : public virtual Poly {
public:
    static constexpr const char *coil_qualified = "coil.test.Executable";
    static constexpr const char *coil_simple = "Executable";
    virtual void execute() = 0;
    Executable *coil_clone() const override = 0;
};
template <class L>
class Executable_coil_fn final : public rt::LambdaBase<Executable> {
public:
    Executable_coil_fn(const char *owner, L f) : rt::LambdaBase<Executable>(owner), f_(std::move(f)) {}
    void execute() override { f_(); }
    Executable_coil_fn *coil_clone() const override { return new Executable_coil_fn(*this); }

private:
    L f_;
};
template <class L>
Executable_coil_fn<L> Executable_coil_lambda(const char *owner, L f) {
    return Executable_coil_fn<L>(owner, std::move(f));
}

} // namespace test
template <>
struct is_poly<test::Executable> : std::true_type {};
namespace test {

class Assertions {
public:
    using Text = Nullable<String>;
    using Value = Nullable<Any>;

    static void assertEquals(const Value &expected, const Value &actual) { assertEquals(expected, actual, null); }
    static void assertEquals(const Value &expected, const Value &actual, const Text &message) {
        if (equal(expected, actual)) return;
        String e = shown(expected), a = shown(actual);
        if (e == a) { // equal texts say nothing: show what differs
            e = named(expected, e);
            a = named(actual, a);
        }
        fail_with(message, "expected: " + e + " but was: " + a);
    }
    static void assertEquals(const Nullable<Double> &expected, const Nullable<Double> &actual, const Nullable<Double> &delta) {
        assertEquals(expected, actual, delta, null);
    }
    static void assertEquals(const Nullable<Double> &expected, const Nullable<Double> &actual, const Nullable<Double> &delta,
                             const Text &message) {
        const Double d = rt::need(delta, "delta is null");
        if (!(d >= 0)) throw Panic("AssertionError: positive delta expected but was: <" + rt::str(d) + ">");
        if (expected.is_null() || actual.is_null()) return assertEquals(any(expected), any(actual), message);
        const Double e = expected.unchecked(), a = actual.unchecked();
        if (e == a || std::fabs(e - a) <= d || (e != e && a != a)) return;
        fail_with(message, "expected: <" + rt::str(e) + "> but was: <" + rt::str(a) + ">");
    }
    static void assertNotEquals(const Value &unexpected, const Value &actual) { assertNotEquals(unexpected, actual, null); }
    static void assertNotEquals(const Value &unexpected, const Value &actual, const Text &message) {
        if (equal(unexpected, actual)) fail_with(message, "expected: not equal but was: " + shown(actual));
    }
    template <class T>
    static void assertArrayEquals(const Nullable<lang::Array<T>> &expected, const Nullable<lang::Array<T>> &actual) {
        if (expected.is_null() || actual.is_null()) {
            if (expected.is_null() != actual.is_null()) failed(expected.is_null() ? "expected array was <null>" : "actual array was <null>");
            return;
        }
        const auto &e = expected.unchecked().coil_items(), &a = actual.unchecked().coil_items();
        if (e.size() != a.size()) {
            failed("array lengths differ, expected: <" + std::to_string(e.size()) + "> but was: <" + std::to_string(a.size()) + ">");
        }
        for (std::size_t i = 0; i < e.size(); i++) {
            if (equal(any(e[i]), any(a[i]))) continue;
            failed("array contents differ at index [" + std::to_string(i) + "], expected: " + shown(any(e[i])) + " but was: " +
                   shown(any(a[i])));
        }
    }
    static void assertTrue(const Nullable<Boolean> &c) { assertTrue(c, null); }
    static void assertTrue(const Nullable<Boolean> &c, const Text &message) {
        if (!rt::need(c, "condition is null")) fail_with(message, "expected: <true> but was: <false>");
    }
    static void assertFalse(const Nullable<Boolean> &c) { assertFalse(c, null); }
    static void assertFalse(const Nullable<Boolean> &c, const Text &message) {
        if (rt::need(c, "condition is null")) fail_with(message, "expected: <false> but was: <true>");
    }
    static void assertNull(const Value &v) { assertNull(v, null); }
    static void assertNull(const Value &v, const Text &message) {
        if (!v.is_null()) fail_with(message, "expected: <null> but was: " + shown(v));
    }
    static void assertNotNull(const Value &v) { assertNotNull(v, null); }
    static void assertNotNull(const Value &v, const Text &message) {
        if (v.is_null()) fail_with(message, "expected: not <null>");
    }
    template <class T>
    static Nullable<T> assertInstanceOf(const Nullable<lang::Class<T>> &, const Value &v) {
        const ObjView o = rt::view(v);
        const T *t = o.template as<T>();
        if (!t) {
            failed("Unexpected " + String(o.is_null() ? "null value" : "type") + ", expected: <" + rt::class_name_of<T>() + "> but was: <" +
                   (o.is_null() ? "null" : o.ops->name(o.p)) + ">");
        }
        return Nullable<T>(*t);
    }
    template <class T>
    static Nullable<T> assertThrows(const Nullable<lang::Class<T>> &type, const Nullable<Executable, true> &code) {
        return assertThrows(type, code, null);
    }
    template <class T>
    static Nullable<T> assertThrows(const Nullable<lang::Class<T>> &, const Nullable<Executable, true> &code, const Text &message) {
        Nullable<Executable, true> mine = code;
        std::shared_ptr<rt::Caught> caught;
        try {
            mine.get("executable").execute();
        } catch (const std::exception &) {
            caught = std::make_shared<rt::Caught>();
        }
        const String wanted = rt::class_name_of<T>();
        if (!caught) fail_with(message, "Expected " + wanted + " to be thrown, but nothing was thrown.");
        if (!caught->template is<T>()) {
            Poly *p = caught->object();
            fail_with(message, "Unexpected exception type thrown, expected: <" + wanted + "> but was: <" +
                                   (p ? p->coil_str() : String("a value")) + ">");
        }
        return caught->template get<T>();
    }
    static void assertDoesNotThrow(const Nullable<Executable, true> &code) { assertDoesNotThrow(code, null); }
    static void assertDoesNotThrow(const Nullable<Executable, true> &code, const Text &message) {
        Nullable<Executable, true> mine = code;
        String what;
        try {
            mine.get("executable").execute();
            return;
        } catch (const std::exception &e) {
            what = e.what();
        }
        fail_with(message, "Unexpected exception thrown: " + what);
    }
    // Runs all of them, then reports those that failed.
    static void assertAll(const Nullable<util::List<Executable>> &all) {
        std::vector<String> failures;
        Nullable<util::List<Executable>> mine = all;
        for (Nullable<Executable, true> e : mine.get("executables").coil_items()) {
            try {
                e.get("executable").execute();
            } catch (const std::exception &x) {
                failures.push_back(x.what());
            }
        }
        if (failures.empty()) return;
        String why = "Multiple Failures (" + std::to_string(failures.size()) + (failures.size() == 1 ? " failure)" : " failures)");
        for (const String &f : failures) why += "\n  " + f;
        failed(why);
    }
    [[noreturn]] static void fail() { failed("failed"); }
    [[noreturn]] static void fail(const Text &message) { failed(message.is_null() ? "failed" : message.unchecked()); }

    // Java's assertEquals(double, double) takes an int, too.
    static bool equal(const Value &a, const Value &b) {
        const ObjView x = rt::view(a), y = rt::view(b);
        if (x.is_null() || y.is_null()) return x.is_null() && y.is_null();
        Double m = 0, n = 0;
        if (x.ops->type(x.p) != y.ops->type(y.p) && number(x, m) && number(y, n)) return m == n;
        return x.ops->equals(x.p, y);
    }
    static String shown(const Value &v) {
        const ObjView o = rt::view(v);
        return "<" + (o.is_null() ? String("null") : o.ops->str(o.p)) + ">";
    }

private:
    template <class T, bool P>
    static Value any(const Nullable<T, P> &v) {
        return rt::any_of(rt::view(v));
    }
    static bool number(const ObjView &v, Double &out) {
        if (const Int *i = v.as<Int>()) out = static_cast<Double>(*i);
        else if (const Float *f = v.as<Float>()) out = static_cast<Double>(*f);
        else if (const Double *d = v.as<Double>()) out = *d;
        else return false;
        return true;
    }
    static String named(const Value &v, const String &text) {
        const ObjView o = rt::view(v);
        return o.is_null() ? text : String(o.ops->name(o.p)) + text;
    }
    [[noreturn]] static void fail_with(const Text &message, const String &why) {
        failed((message.is_null() ? String() : message.unchecked() + " ==> ") + why);
    }
};

// ---- Running --------------------------------------------------------------------

// A test's own hooks, for the application's context and transactions.
struct Around {
    std::function<void()> before, after; // of the test: a failure of before() is the test's
};

class Run {
public:
    // Runs f unless something failed before; the first failure counts, and the
    // others are added to it.
    template <class F>
    void step(F &&f) {
        if (ok()) always(std::forward<F>(f));
    }
    template <class F>
    void always(F &&f) {
        Whereabouts &w = whereabouts();
        w = Whereabouts();
        try {
            f();
        } catch (const std::exception &e) {
            const auto *panic = dynamic_cast<const Panic *>(&e);
            String text = panic ? panic->trace() : String(e.what());
            for (const char *own : {"coil.lang.AssertionError: ", "AssertionError: "}) {
                if (text.compare(0, std::char_traits<char>::length(own), own) == 0) text.erase(0, std::char_traits<char>::length(own));
            }
            const Place p = w.failed.file ? w.failed : w.now;
            if (p.file) text += "\nat " + String(p.file) + ":" + std::to_string(p.line);
            failure += (failure.empty() ? "" : "\n") + text;
            if (failure.empty()) failure = "failed";
        }
        saying() = Saying(); // what the test began to say about a mock
    }
    bool ok() const { return failure.empty(); }
    String failure;
};

struct Case {
    const char *method, *name;
    const char *disabled; // why, or null
    std::function<void(Run &)> run;
};

struct Suite {
    const char *type, *name;
    const char *disabled;
    std::vector<std::function<void()>> before_all, after_all;
    std::vector<Case> cases;
};

inline void indented(const String &text) {
    std::size_t from = 0;
    while (from <= text.size()) {
        const std::size_t end = std::min(text.find('\n', from), text.size());
        std::printf("        %s\n", text.substr(from, end - from).c_str());
        from = end + 1;
    }
}

inline Int millis_since(std::chrono::steady_clock::time_point t) {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t).count();
}

// The program: runs the tests whose "pkg.Class.method" contains the text after
// --tests. Exit code 1 if one failed, or if there is none.
inline int run(const std::vector<Suite> &suites, int argc, char **argv, const std::function<void()> &finish) {
    String filter;
    for (int i = 1; i + 1 < argc; i++) {
        if (String(argv[i]) == "--tests") filter = argv[i + 1];
    }
    std::size_t passed = 0, failures = 0, skipped = 0;
    const auto start = std::chrono::steady_clock::now();
    for (const Suite &s : suites) {
        std::vector<const Case *> chosen;
        bool any = false;
        for (const Case &c : s.cases) {
            if ((String(s.type) + "." + c.method).find(filter) == String::npos) continue;
            chosen.push_back(&c);
            any = any || (!s.disabled && !c.disabled);
        }
        if (chosen.empty()) continue;
        std::printf("%s\n", s.name);
        Run all;
        if (any) {
            for (const auto &f : s.before_all) all.step(f);
        }
        for (const Case *c : chosen) {
            const char *why = s.disabled ? s.disabled : c->disabled;
            if (why) {
                skipped++;
                std::printf("  skip  %s%s%s\n", c->name, *why ? ": " : "", why);
                continue;
            }
            const auto began = std::chrono::steady_clock::now();
            Run r;
            r.failure = all.failure;
            if (r.ok()) c->run(r);
            (r.ok() ? passed : failures)++;
            std::fflush(stderr);
            std::printf("  %s  %s (%lld ms)\n", r.ok() ? "ok  " : "FAIL", c->name, static_cast<long long>(millis_since(began)));
            if (!r.ok()) indented(r.failure);
            std::fflush(stdout);
        }
        if (any) {
            Run after;
            for (const auto &f : s.after_all) after.always(f);
            if (!after.ok()) {
                failures++;
                std::printf("  FAIL  @AfterAll\n");
                indented(after.failure);
            }
        }
        std::printf("\n");
        std::fflush(stdout);
    }
    finish();
    const std::size_t total = passed + failures + skipped;
    if (!total) {
        std::printf(filter.empty() ? "no tests found\n" : "no tests match '%s'\n", filter.c_str());
        return 1;
    }
    std::printf("%zu test%s: %zu passed, %zu failed, %zu skipped (%lld ms)\n", total, total == 1 ? "" : "s", passed, failures,
                skipped, static_cast<long long>(millis_since(start)));
    std::fflush(stdout);
    return failures ? 1 : 0;
}

} // namespace test
} // namespace coil
