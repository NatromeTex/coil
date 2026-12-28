// coil.test's mocks (Mockito). A mock is an object whose class has a hook in
// each method, or a generated subclass of an interface or abstract class. What
// it was told and what it was asked is in a MockState, which copies of the mock
// share: Coil objects are values.
//
// Arguments are copies too, so an argument matches one with the same contents
// unless its class has an equals() (alike(), below).
#pragma once

#include <coil/runtime.hpp>

#include <algorithm>
#include <functional>
#include <map>
#include <typeindex>

namespace coil {
namespace test {

[[noreturn]] inline void failed(const String &message) { throw Panic("AssertionError: " + message); }

// ---- Arguments ------------------------------------------------------------------

// How objects of a project class are compared: registered by generated code.
using Like = bool (*)(const ObjView &, const ObjView &);
inline std::map<std::type_index, Like> &likes() {
    static std::map<std::type_index, Like> all;
    return all;
}
template <class T>
bool like_as(Like f) {
    likes()[std::type_index(typeid(T))] = f;
    return true;
}

bool alike_views(const ObjView &a, const ObjView &b);

template <class T>
struct is_like_items : std::false_type {};
template <class T>
struct is_like_items<util::List<T>> : std::true_type {};
template <class T>
struct is_like_items<util::Iterable<T>> : std::true_type {};
template <class T>
struct is_like_items<util::Collection<T>> : std::true_type {};

template <class T>
bool alike(const T &a, const T &b) {
    if constexpr (is_like_items<T>::value) {
        const auto &x = a.coil_items(), &y = b.coil_items();
        if (x.size() != y.size()) return false;
        for (std::size_t i = 0; i < x.size(); i++) {
            if (!alike(x[i], y[i])) return false;
        }
        return true;
    } else {
        return alike_views(rt::view(a), rt::view(b));
    }
}
template <class T, bool P>
bool alike(const Nullable<T, P> &a, const Nullable<T, P> &b) {
    if (a.is_null() || b.is_null()) return a.is_null() && b.is_null();
    return alike(a.unchecked(), b.unchecked());
}
template <class T>
bool alike(const Shared<T> &a, const Shared<T> &b) {
    return a.handle() == b.handle() || alike(a.ref(), b.ref());
}

inline bool alike_views(const ObjView &a, const ObjView &b) {
    if (a.is_null() || b.is_null()) return a.is_null() && b.is_null();
    if (a.p == b.p || a.ops->equals(a.p, b)) return true;
    if (a.ops->type(a.p) != b.ops->type(b.p)) return false;
    const auto f = likes().find(std::type_index(a.ops->type(a.p)));
    return f != likes().end() && f->second(a, b);
}

struct Arg {
    Nullable<Any> value;
    Like like;
    ObjView view() const { return value.is_null() ? ObjView{} : value.unchecked().view(); }
};

template <class T, bool P>
Arg arg(const Nullable<T, P> &v) {
    return {rt::any_of(rt::view(v)), [](const ObjView &a, const ObjView &b) {
                if constexpr (is_like_items<T>::value) {
                    const T *x = a.template as<T>(), *y = b.template as<T>();
                    if (x && y) return alike(*x, *y);
                }
                return alike_views(a, b);
            }};
}
template <class T>
Arg arg(const Shared<T> &v) {
    return test::arg(v.ref());
}

inline String shown(const ObjView &v) {
    if (v.is_null()) return "null";
    const String s = v.ops->str(v.p);
    return v.ops->type(v.p) == typeid(String) ? "\"" + s + "\"" : s;
}

// ---- What a mock remembers ------------------------------------------------------

struct Matcher {
    std::function<bool(const ObjView &)> matches;
    String shown;
    std::function<void(const ObjView &)> capture; // of an ArgumentCaptor
};

// A call on a mock, as when() and verify() describe it.
struct Wanted {
    String method; // "find(Int)"
    std::vector<Arg> args;
    std::vector<Matcher> matchers; // none, or one for each argument

    bool matches(const String &m, const std::vector<Arg> &given) const {
        if (m != method || given.size() != args.size()) return false;
        for (std::size_t i = 0; i < given.size(); i++) {
            if (matchers.empty() ? !args[i].like(args[i].view(), given[i].view()) : !matchers[i].matches(given[i].view())) return false;
        }
        return true;
    }
};

inline String call_text(const String &mock, const String &method, const std::vector<Arg> &args, const std::vector<Matcher> &matchers) {
    String out = mock + "." + method.substr(0, method.find('(')) + "(";
    for (std::size_t i = 0; i < args.size(); i++) {
        out += (i ? ", " : "") + (matchers.empty() ? shown(args[i].view()) : matchers[i].shown);
    }
    return out + ")";
}

class InvocationOnMock : public Object {
public:
    static constexpr const char *coil_qualified = "coil.test.InvocationOnMock";
    static constexpr const char *coil_simple = "InvocationOnMock";
    InvocationOnMock() = default;
    InvocationOnMock(String method, std::vector<Arg> args) : method_(std::move(method)), args_(std::move(args)) {}

    Nullable<Any> getArgument(const Nullable<Int> &index) { return at(index).value; }
    template <class T>
    Nullable<T> getArgument(const Nullable<Int> &index, const Nullable<lang::Class<T>> &) {
        return rt::cast<T>(at(index).value, rt::class_name_of<T>());
    }
    Nullable<util::List<Any>> getArguments() {
        util::List<Any> out;
        for (const Arg &a : args_) out.add(a.value);
        return out;
    }
    Nullable<String> getMethodName() { return method_.substr(0, method_.find('(')); }
    String coil_str() const { return call_text("mock", method_, args_, {}); }
    bool coil_eq(const InvocationOnMock &o) const { return this == &o; }
    Int coil_hash() const { return rt::jhash(coil_str()); }
    Nullable<String> toString() { return coil_str(); }

private:
    const Arg &at(const Nullable<Int> &index) const {
        const Int i = rt::need(index, "index is null");
        if (i < 0 || static_cast<std::size_t>(i) >= args_.size()) {
            throw Panic("IndexOutOfBoundsException: argument " + rt::str(i) + " of a call with " + rt::str(Int(args_.size())));
        }
        return args_[static_cast<std::size_t>(i)];
    }
    String method_;
    std::vector<Arg> args_;
};

using Answering = std::function<Nullable<Any>(InvocationOnMock &)>;

struct Stub {
    Wanted wanted;
    std::vector<Answering> answers; // one after another; the last one stays
    std::size_t next = 0;
};

struct MockState {
    explicit MockState(String n) : name(std::move(n)) {}
    struct Call {
        String method;
        std::vector<Arg> args;
        bool verified = false;
    };
    const String name;
    std::mutex lock; // the server's threads call mocks, too
    std::vector<std::shared_ptr<Stub>> stubs;
    std::vector<Call> calls;
};

inline String text(const MockState &s, const String &method, const std::vector<Arg> &args, const std::vector<Matcher> &m) {
    return call_text(s.name, method, args, m);
}

class VerificationMode : public Object {
public:
    static constexpr const char *coil_qualified = "coil.test.VerificationMode";
    static constexpr const char *coil_simple = "VerificationMode";
    VerificationMode() = default;
    VerificationMode(Int least, Int most) : least(least), most(most) {}
    Int least = 1, most = 1; // most -1: any number
    String coil_str() const { return coil_simple; }
    bool coil_eq(const VerificationMode &o) const { return least == o.least && most == o.most; }
    Int coil_hash() const { return least; }
    Nullable<String> toString() { return coil_str(); }
};

// What the test's thread is in the middle of saying: the matchers of the next
// call, the last call (which when() is about), and what doReturn(...).when(m)
// and verify(m) want of m's next one.
struct Saying {
    std::vector<Matcher> matchers;
    std::shared_ptr<MockState> last;
    Wanted last_call;
    std::shared_ptr<MockState> telling;
    std::vector<Answering> answers;
    std::shared_ptr<MockState> checking;
    VerificationMode mode;
};
inline Saying &saying() {
    static thread_local Saying s;
    return s;
}

inline String times(Int n) { return n == 1 ? "1 time" : rt::str(n) + " times"; }

inline void check_calls(MockState &s, const Wanted &w, const VerificationMode &mode) {
    std::vector<MockState::Call *> found;
    for (auto &c : s.calls) {
        if (w.matches(c.method, c.args)) found.push_back(&c);
    }
    const Int n = static_cast<Int>(found.size());
    const String call = text(s, w.method, w.args, w.matchers);
    if (n < mode.least && !n) {
        String why = "Wanted but not invoked: " + call;
        if (s.calls.empty()) failed(why + "; there were no interactions with this mock");
        why += "; the interactions with this mock were:";
        for (const auto &c : s.calls) why += "\n  " + text(s, c.method, c.args, {});
        failed(why);
    }
    if (n < mode.least || (mode.most >= 0 && n > mode.most)) {
        if (!mode.most) failed("Never wanted: " + call + "; but it was invoked " + times(n));
        const char *bound = mode.most == mode.least ? "" : n < mode.least ? "at least " : "at most ";
        failed(call + ": wanted " + bound + times(n < mode.least ? mode.least : mode.most) + ", but it was " + times(n));
    }
    for (auto *c : found) {
        c->verified = true;
        for (std::size_t i = 0; i < w.matchers.size(); i++) {
            if (w.matchers[i].capture) w.matchers[i].capture(c->args[i].view());
        }
    }
}

// Mockito's RETURNS_DEFAULTS: 0, false, an empty collection or Optional, null.
template <class R>
struct empty_value {
    static R get() { return R(); }
};
template <>
struct empty_value<Nullable<Int>> { static Nullable<Int> get() { return Int(0); } };
template <>
struct empty_value<Nullable<Double>> { static Nullable<Double> get() { return Double(0); } };
template <>
struct empty_value<Nullable<Float>> { static Nullable<Float> get() { return Float(0); } };
template <>
struct empty_value<Nullable<Boolean>> { static Nullable<Boolean> get() { return false; } };
template <>
struct empty_value<Nullable<Char>> { static Nullable<Char> get() { return Char(0); } };
template <class T>
struct empty_value<Nullable<util::List<T>>> { static Nullable<util::List<T>> get() { return util::List<T>(); } };
template <class T>
struct empty_value<Nullable<util::Iterable<T>>> { static Nullable<util::Iterable<T>> get() { return util::List<T>(); } };
template <class T>
struct empty_value<Nullable<util::Collection<T>>> { static Nullable<util::Collection<T>> get() { return util::List<T>(); } };
template <class T>
struct empty_value<Nullable<util::Set<T>>> { static Nullable<util::Set<T>> get() { return util::Set<T>(); } };
template <class K, class V>
struct empty_value<Nullable<util::Map<K, V>>> { static Nullable<util::Map<K, V>> get() { return util::Map<K, V>(); } };
template <class T>
struct empty_value<Nullable<util::Optional<T>>> { static Nullable<util::Optional<T>> get() { return util::Optional<T>(); } };

template <class T, bool P>
Nullable<T, P> answer_as(const Nullable<Any> &v, const MockState &s, const String &method, Nullable<T, P> *) {
    if constexpr (std::is_same_v<T, Any>) {
        return v;
    } else {
        if (v.is_null()) return null;
        const ObjView o = v.unchecked().view();
        const T *t = o.template as<T>();
        if (!t) {
            throw Panic("WrongTypeOfReturnValue: " + String(o.ops->name(o.p)) + " cannot be returned by " +
                        method.substr(0, method.find('(')) + "() of mock " + s.name + ", which returns " + rt::class_name_of<T>());
        }
        return Nullable<T, P>(*t);
    }
}

// The hook in method `method` of a mock.
template <class R>
R mocked(const std::shared_ptr<MockState> &s, const char *method, std::vector<Arg> args) {
    Saying &now = saying();
    std::vector<Matcher> matchers;
    matchers.swap(now.matchers);
    if (!matchers.empty() && matchers.size() != args.size()) {
        now = Saying();
        throw Panic("InvalidUseOfMatchersException: " + rt::str(Int(args.size())) + " matchers expected, " +
                    rt::str(Int(matchers.size())) + " recorded: when one argument of " + String(method) +
                    " is a matcher, all must be (use eq(value))");
    }
    Answering answer;
    {
        std::lock_guard<std::mutex> lk(s->lock);
        if (now.checking == s) {
            now.checking = nullptr;
            check_calls(*s, Wanted{method, std::move(args), std::move(matchers)}, now.mode);
        } else if (now.telling == s) {
            now.telling = nullptr;
            s->stubs.push_back(std::make_shared<Stub>(Stub{{method, std::move(args), std::move(matchers)}, std::move(now.answers), 0}));
            now.answers.clear();
        } else {
            s->calls.push_back({method, args, false});
            for (std::size_t i = s->stubs.size(); i-- > 0 && !answer;) {
                Stub &stub = *s->stubs[i];
                // when(mock.m(any())): the matchers' own values don't matter here.
                if (!matchers.empty() || !stub.wanted.matches(method, args) || stub.answers.empty()) continue;
                answer = stub.answers[stub.next];
                if (stub.next + 1 < stub.answers.size()) stub.next++;
            }
            now.last = s;
            now.last_call = Wanted{method, args, std::move(matchers)};
        }
    }
    if (answer) {
        InvocationOnMock invocation(method, std::move(args));
        if constexpr (std::is_void_v<R>) {
            answer(invocation);
            return;
        } else {
            return answer_as(answer(invocation), *s, method, static_cast<R *>(nullptr));
        }
    }
    if constexpr (!std::is_void_v<R>) return empty_value<R>::get();
}

// What a class with mocks has: null in other objects.
struct Mocked {
    std::shared_ptr<MockState> coil_mock;
};

// The Object side of a mock of an interface.
template <class Iface>
class MockBase : public Iface, public Object, public Mocked {
public:
    MockBase() { coil_mock = std::make_shared<MockState>(Iface::coil_simple); }

    const Object &coil_obj() const override { return *this; }
    const char *coil_class_name() const override { return Iface::coil_qualified; }
    String coil_str() override { return String("Mock for ") + Iface::coil_simple; }
    Int coil_hash() override { return static_cast<Int>(this->identity()); }
    bool coil_equals(const ObjView &o) override {
        const Iface *other = o.template as<Iface>();
        const MockBase *mock = other ? dynamic_cast<const MockBase *>(other) : nullptr;
        return mock && mock->coil_mock == coil_mock;
    }
};

// ---- Repositories ---------------------------------------------------------------

template <class Iface, class T, class ID>
class CrudRepositoryMock : public MockBase<Iface> {
public:
    using Iface::findAll;
    Nullable<T> save(Nullable<T> e) override { return call<Nullable<T>>("save(T)", {test::arg(e)}); }
    Nullable<util::List<T>> saveAll(Nullable<util::Iterable<T>> es) override {
        return call<Nullable<util::List<T>>>("saveAll(Iterable)", {test::arg(es)});
    }
    Nullable<util::Optional<T>> findById(Nullable<ID> id) override {
        return call<Nullable<util::Optional<T>>>("findById(ID)", {test::arg(id)});
    }
    Nullable<Boolean> existsById(Nullable<ID> id) override { return call<Nullable<Boolean>>("existsById(ID)", {test::arg(id)}); }
    Nullable<util::List<T>> findAll() override { return call<Nullable<util::List<T>>>("findAll()", {}); }
    Nullable<util::List<T>> findAllById(Nullable<util::Iterable<ID>> ids) override {
        return call<Nullable<util::List<T>>>("findAllById(Iterable)", {test::arg(ids)});
    }
    Nullable<Int> count() override { return call<Nullable<Int>>("count()", {}); }
    void deleteById(Nullable<ID> id) override { call<void>("deleteById(ID)", {test::arg(id)}); }
    void delete_(Nullable<T> e) override { call<void>("delete(T)", {test::arg(e)}); }
    void deleteAllById(Nullable<util::Iterable<ID>> ids) override { call<void>("deleteAllById(Iterable)", {test::arg(ids)}); }
    void deleteAll(Nullable<util::Iterable<T>> es) override { call<void>("deleteAll(Iterable)", {test::arg(es)}); }
    void deleteAll() override { call<void>("deleteAll()", {}); }

protected:
    template <class R>
    R call(const char *method, std::vector<Arg> args) {
        return mocked<R>(this->coil_mock, method, std::move(args));
    }
};

template <class Iface, class T, class ID>
class JpaRepositoryMock : public CrudRepositoryMock<Iface, T, ID> {
public:
    using CrudRepositoryMock<Iface, T, ID>::findAll;
    Nullable<util::List<T>> findAll(Nullable<data::Sort> sort) override {
        return this->template call<Nullable<util::List<T>>>("findAll(Sort)", {test::arg(sort)});
    }
    Nullable<data::Page<T>> findAll(Nullable<data::Pageable> page) override {
        return this->template call<Nullable<data::Page<T>>>("findAll(Pageable)", {test::arg(page)});
    }
};

// ---- Saying what a mock does ----------------------------------------------------

class Answer : public virtual Poly {
public:
    static constexpr const char *coil_qualified = "coil.test.Answer";
    static constexpr const char *coil_simple = "Answer";
    virtual Nullable<Any> answer(Nullable<InvocationOnMock> invocation) = 0;
    Answer *coil_clone() const override = 0;
};
template <class L>
class Answer_coil_fn final : public rt::LambdaBase<Answer> {
public:
    Answer_coil_fn(const char *owner, L f) : rt::LambdaBase<Answer>(owner), f_(std::move(f)) {}
    Nullable<Any> answer(Nullable<InvocationOnMock> i) override { return f_(std::move(i)); }
    Answer_coil_fn *coil_clone() const override { return new Answer_coil_fn(*this); }

private:
    L f_;
};
template <class L>
Answer_coil_fn<L> Answer_coil_lambda(const char *owner, L f) {
    return Answer_coil_fn<L>(owner, std::move(f));
}

} // namespace test
template <>
struct is_poly<test::Answer> : std::true_type {};
namespace test {

inline Answering returning(Nullable<Any> v) {
    return [v = std::move(v)](InvocationOnMock &) { return v; };
}
template <class X>
Answering throwing(const X &x) {
    if (rt::view(x).is_null()) throw Panic("MockitoException: Cannot stub with null throwable");
    auto error = std::make_shared<rt::Thrown>(rt::thrown(x, "throwable"));
    return [error](InvocationOnMock &) -> Nullable<Any> { throw rt::Thrown(*error); };
}
inline Answering answering(const Nullable<Answer, true> &a) {
    rt::need(a, "answer is null");
    auto held = std::make_shared<Nullable<Answer, true>>(a);
    return [held](InvocationOnMock &i) { return held->get("answer").answer(Nullable<InvocationOnMock>(i)); };
}

template <class Self>
class TestHandle : public Object {
public:
    static constexpr bool coil_handle = true;
    String coil_str() const { return Self::coil_qualified; }
    bool coil_eq(const Self &o) const { return this == &o; }
    Int coil_hash() const { return 1; }
    Nullable<String> toString() { return coil_str(); }
};

template <class T>
class OngoingStubbing : public TestHandle<OngoingStubbing<T>> {
public:
    static constexpr const char *coil_qualified = "coil.test.OngoingStubbing";
    static constexpr const char *coil_simple = "OngoingStubbing";
    OngoingStubbing() = default;
    OngoingStubbing(std::shared_ptr<MockState> mock, Wanted w) : mock_(std::move(mock)), stub_(std::make_shared<Stub>()) {
        stub_->wanted = std::move(w);
    }
    Nullable<OngoingStubbing> thenReturn(const Nullable<T> &v) { return then(returning(rt::any_of(rt::view(v)))); }
    Nullable<OngoingStubbing> thenReturn(const Nullable<T> &v, const Nullable<util::List<T>> &more) {
        thenReturn(v);
        for (const auto &m : more.get("values").coil_items()) thenReturn(m);
        return *this;
    }
    template <class X>
    Nullable<OngoingStubbing> thenThrow(const X &x) {
        return then(throwing(x));
    }
    Nullable<OngoingStubbing> thenAnswer(const Nullable<Answer, true> &a) { return then(answering(a)); }

private:
    Nullable<OngoingStubbing> then(Answering a) {
        std::lock_guard<std::mutex> lk(mock_->lock);
        if (stub_->answers.empty()) mock_->stubs.push_back(stub_);
        stub_->answers.push_back(std::move(a));
        return *this;
    }
    std::shared_ptr<MockState> mock_;
    std::shared_ptr<Stub> stub_;
};

template <class T, bool P>
std::shared_ptr<MockState> state_of(const Nullable<T, P> &mock, const char *what) {
    std::shared_ptr<MockState> s;
    if (!mock.is_null()) {
        if constexpr (std::is_same_v<T, Any>) {
            // an Object: not known to be one
        } else if constexpr (std::is_base_of_v<Poly, T>) {
            if (const auto *m = dynamic_cast<const Mocked *>(static_cast<const Poly *>(&mock.unchecked()))) s = m->coil_mock;
        } else if constexpr (std::is_base_of_v<Mocked, T>) {
            s = mock.unchecked().coil_mock;
        }
    }
    if (!s) {
        saying() = Saying();
        throw Panic("NotAMockException: Argument passed to " + String(what) + "() is " +
                    (mock.is_null() ? "null" : "of type " + String(rt::class_name_of<T>()) + " and is not a mock"));
    }
    return s;
}
template <class T>
std::shared_ptr<MockState> state_of(const Shared<T> &mock, const char *what) {
    return state_of(mock.ref(), what);
}

class Stubber : public TestHandle<Stubber> {
public:
    static constexpr const char *coil_qualified = "coil.test.Stubber";
    static constexpr const char *coil_simple = "Stubber";
    Stubber() = default;
    explicit Stubber(Answering a) { answers_.push_back(std::move(a)); }
    template <class T>
    Nullable<T> when(const Nullable<T> &mock) {
        auto s = state_of(mock, "when");
        saying().telling = std::move(s);
        saying().answers = answers_;
        return mock;
    }
    Nullable<Stubber> doReturn(const Nullable<Any> &v) { return then(returning(v)); }
    Nullable<Stubber> doNothing() { return then(returning(null)); }
    Nullable<Stubber> doAnswer(const Nullable<Answer, true> &a) { return then(answering(a)); }
    template <class X>
    Nullable<Stubber> doThrow(const X &x) {
        return then(throwing(x));
    }

private:
    Nullable<Stubber> then(Answering a) {
        answers_.push_back(std::move(a));
        return *this;
    }
    std::vector<Answering> answers_;
};

// ---- Matchers -------------------------------------------------------------------

inline NullT match(String shown, std::function<bool(const ObjView &)> f, std::function<void(const ObjView &)> capture = {}) {
    saying().matchers.push_back({std::move(f), std::move(shown), std::move(capture)});
    return null;
}
template <class T>
Nullable<T> match_of(const char *shown, Nullable<T> v) {
    match(shown, [](const ObjView &o) { return o.template as<T>() != nullptr; });
    return v;
}

class ArgumentMatchers {
public:
    static NullT any() {
        return match("<any>", [](const ObjView &) { return true; });
    }
    template <class T>
    static Nullable<T> any(const Nullable<lang::Class<T>> &) {
        match("<any " + lang::Class<T>::simple() + ">", [](const ObjView &o) { return o.template as<T>() != nullptr; });
        return null;
    }
    static Nullable<Int> anyInt() { return match_of<Int>("<any Int>", Int(0)); }
    static Nullable<Double> anyDouble() { return match_of<Double>("<any Double>", Double(0)); }
    static Nullable<Float> anyFloat() { return match_of<Float>("<any Float>", Float(0)); }
    static Nullable<Boolean> anyBoolean() { return match_of<Boolean>("<any Boolean>", false); }
    static Nullable<Char> anyChar() { return match_of<Char>("<any Char>", Char(0)); }
    static Nullable<String> anyString() { return match_of<String>("<any String>", String()); }
    static NullT isNull() {
        return match("isNull()", [](const ObjView &o) { return o.is_null(); });
    }
    static NullT notNull() {
        return match("notNull()", [](const ObjView &o) { return !o.is_null(); });
    }
    template <class T>
    static Nullable<T> eq(const Nullable<T> &v) {
        const Arg a = test::arg(v);
        match(shown(a.view()), [a](const ObjView &o) { return a.like(a.view(), o); });
        return v;
    }
    template <class T>
    static Nullable<T> argThat(const Nullable<lang::Class<T>> &, const Nullable<util::function::Predicate<T>> &p) {
        rt::need(p, "matcher is null");
        match("<custom argument matcher>", [p](const ObjView &o) {
            const T *t = o.template as<T>();
            if (!t && !o.is_null()) return false;
            Nullable<util::function::Predicate<T>> mine = p;
            return mine.get("matcher").test(t ? Nullable<T>(*t) : Nullable<T>()).get("test()");
        });
        return null;
    }
    static Nullable<String> startsWith(const Nullable<String> &v) {
        const String want = rt::need(v, "prefix is null");
        return text("startsWith(\"" + want + "\")", [want](const String &s) { return s.compare(0, want.size(), want) == 0; });
    }
    static Nullable<String> endsWith(const Nullable<String> &v) {
        const String want = rt::need(v, "suffix is null");
        return text("endsWith(\"" + want + "\")", [want](const String &s) {
            return s.size() >= want.size() && s.compare(s.size() - want.size(), want.size(), want) == 0;
        });
    }
    static Nullable<String> contains(const Nullable<String> &v) {
        const String want = rt::need(v, "substring is null");
        return text("contains(\"" + want + "\")", [want](const String &s) { return s.find(want) != String::npos; });
    }

private:
    static Nullable<String> text(String shown, std::function<bool(const String &)> f) {
        match(std::move(shown), [f = std::move(f)](const ObjView &o) {
            const String *s = o.template as<String>();
            return s && f(*s);
        });
        return String();
    }
};

template <class T>
class ArgumentCaptor : public TestHandle<ArgumentCaptor<T>> {
public:
    static constexpr const char *coil_qualified = "coil.test.ArgumentCaptor";
    static constexpr const char *coil_simple = "ArgumentCaptor";
    static Nullable<ArgumentCaptor> forClass(const Nullable<lang::Class<T>> &) { return ArgumentCaptor(); }
    Nullable<T> capture() {
        auto values = values_;
        match("<Capturing argument>", [](const ObjView &) { return true; }, [values](const ObjView &o) {
            const T *t = o.template as<T>();
            values->push_back(t ? Nullable<T>(*t) : Nullable<T>());
        });
        return null;
    }
    Nullable<T> getValue() {
        if (values_->empty()) {
            throw Panic("MockitoException: No argument value was captured! Did you forget to use capture() in verify()?");
        }
        return values_->back();
    }
    Nullable<util::List<T>> getAllValues() {
        util::List<T> out;
        for (const auto &v : *values_) out.add(v);
        return out;
    }

private:
    std::shared_ptr<std::vector<Nullable<T>>> values_ = std::make_shared<std::vector<Nullable<T>>>();
};

class Mockito : public ArgumentMatchers {
public:
    template <class T>
    static Nullable<T> mock(const Nullable<lang::Class<T>> &) {
        return T::coil_mock_new();
    }
    template <class T>
    static Nullable<OngoingStubbing<T>> when(const Nullable<T> &) {
        Saying &now = saying();
        if (!now.last) {
            throw Panic("MissingMethodInvocationException: when() requires an argument which has to be 'a method call on a "
                        "mock', as in when(mock.find(1)).thenReturn(item)");
        }
        std::shared_ptr<MockState> s = std::move(now.last);
        now.last = nullptr;
        {
            std::lock_guard<std::mutex> lk(s->lock); // it was not a call of the code under test
            for (std::size_t i = s->calls.size(); i-- > 0;) {
                if (s->calls[i].method != now.last_call.method) continue;
                s->calls.erase(s->calls.begin() + static_cast<std::ptrdiff_t>(i));
                break;
            }
        }
        return OngoingStubbing<T>(s, std::move(now.last_call));
    }
    static Nullable<Stubber> doReturn(const Nullable<Any> &v) { return Stubber(returning(v)); }
    static Nullable<Stubber> doNothing() { return Stubber(returning(null)); }
    static Nullable<Stubber> doAnswer(const Nullable<Answer, true> &a) { return Stubber(answering(a)); }
    template <class X>
    static Nullable<Stubber> doThrow(const X &x) {
        return Stubber(throwing(x));
    }

    template <class T>
    static Nullable<T> verify(const Nullable<T> &mock) {
        return verify(mock, Nullable<VerificationMode>(VerificationMode()));
    }
    template <class T>
    static Nullable<T> verify(const Nullable<T> &mock, const Nullable<VerificationMode> &mode) {
        auto s = state_of(mock, "verify");
        saying().checking = std::move(s);
        saying().mode = rt::need(mode, "mode is null");
        return mock;
    }
    static Nullable<VerificationMode> times(const Nullable<Int> &n) { return VerificationMode(count(n), count(n)); }
    static Nullable<VerificationMode> never() { return VerificationMode(0, 0); }
    static Nullable<VerificationMode> atLeastOnce() { return VerificationMode(1, -1); }
    static Nullable<VerificationMode> atLeast(const Nullable<Int> &n) { return VerificationMode(count(n), -1); }
    static Nullable<VerificationMode> atMost(const Nullable<Int> &n) { return VerificationMode(0, count(n)); }
    template <class T>
    static void verifyNoInteractions(const Nullable<T> &mock) {
        auto s = state_of(mock, "verifyNoInteractions");
        std::lock_guard<std::mutex> lk(s->lock);
        if (!s->calls.empty()) failed("No interactions wanted here, but there was: " + said(*s, false));
    }
    template <class T>
    static void verifyNoMoreInteractions(const Nullable<T> &mock) {
        auto s = state_of(mock, "verifyNoMoreInteractions");
        std::lock_guard<std::mutex> lk(s->lock);
        const String more = said(*s, true);
        if (!more.empty()) failed("No more interactions wanted here, but there was: " + more);
    }
    template <class T>
    static void reset(const Nullable<T> &mock) {
        auto s = state_of(mock, "reset");
        std::lock_guard<std::mutex> lk(s->lock);
        s->calls.clear();
        s->stubs.clear();
    }

private:
    static Int count(const Nullable<Int> &n) {
        const Int v = rt::need(n, "number of invocations is null");
        if (v < 0) throw Panic("MockitoException: Negative value is not allowed here");
        return v;
    }
    static String said(const MockState &s, bool unverified) {
        for (const auto &c : s.calls) {
            if (!unverified || !c.verified) return test::text(s, c.method, c.args, {});
        }
        return String();
    }
};

} // namespace test
} // namespace coil
