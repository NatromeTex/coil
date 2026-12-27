// Coil's functional interfaces (java.util.function's, Runnable, Comparable,
// Comparator) and the adapters that turn a C++ lambda into one of them.
// Included by <coil/runtime.hpp> before the collections, whose forEach /
// removeIf / sort(Comparator) take them.
//
// An interface is an abstract hierarchy class (virtual ::coil::Poly), held
// on the heap by Nullable<I> and cloned on copy like every hierarchy object.
// A Coil lambda becomes an adapter object deriving the interface:
//   Function_coil_lambda<T, R>("pkg.Main", [=](Nullable<T> x) -> Nullable<R> { ... })
// Its methods take and return Nullable values by value, as generated
// methods do, so a project class implementing the interface overrides them.
#pragma once

#include <coil/runtime.hpp>

#include <cstdio>

namespace coil {

namespace rt {

// The Object side of a lambda: an identity, "pkg.Main$$Lambda@1f", and
// equals() by identity, as Java's lambdas have.
template <class Iface>
class LambdaBase : public Iface, public Object {
public:
    explicit LambdaBase(const char *owner) : owner_(owner) {}

    const Object &coil_obj() const override { return *this; }
    const char *coil_class_name() const override { return "Lambda"; }
    String coil_str() override {
        char buf[32];
        std::snprintf(buf, sizeof buf, "$$Lambda@%x", static_cast<unsigned>(coil_hash()));
        return String(owner_) + buf;
    }
    Int coil_hash() override { return static_cast<Int>(static_cast<std::uint32_t>(identity() * 0x9E3779B9u)); }
    bool coil_equals(const ObjView &o) override;

private:
    const char *owner_;
};

} // namespace rt

// ---- java.lang ----------------------------------------------------------------

namespace lang {

class Runnable : public virtual Poly {
public:
    virtual void run() = 0;
    Runnable *coil_clone() const override = 0;
};

template <class T>
class Comparable : public virtual Poly {
public:
    virtual Nullable<Int> compareTo(Nullable<T> o) = 0;
    Comparable *coil_clone() const override = 0;
};

// try (R r = ...): r.close() runs when the block ends.
class AutoCloseable : public virtual Poly {
public:
    virtual void close() = 0;
    AutoCloseable *coil_clone() const override = 0;
};

} // namespace lang

// ---- java.util.Comparator / java.util.function ---------------------------------

namespace util {

template <class T>
class Comparator : public virtual Poly {
public:
    virtual Nullable<Int> compare(Nullable<T> a, Nullable<T> b) = 0;
    Comparator *coil_clone() const override = 0;

    Nullable<Comparator<T>> reversed();
    Nullable<Comparator<T>> thenComparing(Nullable<Comparator<T>> other);
};

namespace function {

template <class T>
class Supplier : public virtual Poly {
public:
    virtual Nullable<T> get() = 0;
    Supplier *coil_clone() const override = 0;
};

template <class T>
class Consumer : public virtual Poly {
public:
    virtual void accept(Nullable<T> t) = 0;
    Consumer *coil_clone() const override = 0;
};

template <class T, class U>
class BiConsumer : public virtual Poly {
public:
    virtual void accept(Nullable<T> t, Nullable<U> u) = 0;
    BiConsumer *coil_clone() const override = 0;
};

template <class T, class R>
class Function : public virtual Poly {
public:
    virtual Nullable<R> apply(Nullable<T> t) = 0;
    Function *coil_clone() const override = 0;
};

template <class T, class U, class R>
class BiFunction : public virtual Poly {
public:
    virtual Nullable<R> apply(Nullable<T> t, Nullable<U> u) = 0;
    BiFunction *coil_clone() const override = 0;
};

template <class T>
class Predicate : public virtual Poly {
public:
    virtual Nullable<Boolean> test(Nullable<T> t) = 0;
    Predicate *coil_clone() const override = 0;

    Nullable<Predicate<T>> negate();
};

} // namespace function
} // namespace util

template <>
struct is_poly<lang::Runnable> : std::true_type {};
template <>
struct is_poly<lang::AutoCloseable> : std::true_type {};
template <class T>
struct is_poly<lang::Comparable<T>> : std::true_type {};
template <class T>
struct is_poly<util::Comparator<T>> : std::true_type {};
template <class T>
struct is_poly<util::function::Supplier<T>> : std::true_type {};
template <class T>
struct is_poly<util::function::Consumer<T>> : std::true_type {};
template <class T, class U>
struct is_poly<util::function::BiConsumer<T, U>> : std::true_type {};
template <class T, class R>
struct is_poly<util::function::Function<T, R>> : std::true_type {};
template <class T, class U, class R>
struct is_poly<util::function::BiFunction<T, U, R>> : std::true_type {};
template <class T>
struct is_poly<util::function::Predicate<T>> : std::true_type {};

// ---- Lambda adapters -------------------------------------------------------------
// X_coil_lambda<type arguments>(owner, f): interface X implemented by f.

#define COIL_LAMBDA_ADAPTER(NS, NAME, TPARAMS, TARGS, RET, METHOD, PARAMS, CALL)                  \
    namespace NS {                                                                               \
    template <TPARAMS, class L>                                                                  \
    class NAME##_coil_fn final : public ::coil::rt::LambdaBase<NAME<TARGS>> {                    \
    public:                                                                                      \
        NAME##_coil_fn(const char *owner, L f) : ::coil::rt::LambdaBase<NAME<TARGS>>(owner), f_(std::move(f)) {} \
        RET METHOD PARAMS override { return f_ CALL; }                                           \
        NAME##_coil_fn *coil_clone() const override { return new NAME##_coil_fn(*this); }       \
                                                                                                 \
    private:                                                                                     \
        L f_;                                                                                    \
    };                                                                                           \
    template <TPARAMS, class L>                                                                  \
    NAME##_coil_fn<TARGS, L> NAME##_coil_lambda(const char *owner, L f) {                       \
        return NAME##_coil_fn<TARGS, L>(owner, std::move(f));                                    \
    }                                                                                            \
    }

#define COIL_COMMA ,

namespace lang {
template <class L>
class Runnable_coil_fn final : public rt::LambdaBase<Runnable> {
public:
    Runnable_coil_fn(const char *owner, L f) : rt::LambdaBase<Runnable>(owner), f_(std::move(f)) {}
    void run() override { f_(); }
    Runnable_coil_fn *coil_clone() const override { return new Runnable_coil_fn(*this); }

private:
    L f_;
};
template <class L>
Runnable_coil_fn<L> Runnable_coil_lambda(const char *owner, L f) {
    return Runnable_coil_fn<L>(owner, std::move(f));
}
template <class L>
class AutoCloseable_coil_fn final : public rt::LambdaBase<AutoCloseable> {
public:
    AutoCloseable_coil_fn(const char *owner, L f) : rt::LambdaBase<AutoCloseable>(owner), f_(std::move(f)) {}
    void close() override { f_(); }
    AutoCloseable_coil_fn *coil_clone() const override { return new AutoCloseable_coil_fn(*this); }

private:
    L f_;
};
template <class L>
AutoCloseable_coil_fn<L> AutoCloseable_coil_lambda(const char *owner, L f) {
    return AutoCloseable_coil_fn<L>(owner, std::move(f));
}
} // namespace lang

COIL_LAMBDA_ADAPTER(lang, Comparable, class T, T, Nullable<Int>, compareTo, (Nullable<T> o), (std::move(o)))
COIL_LAMBDA_ADAPTER(util, Comparator, class T, T, Nullable<Int>, compare, (Nullable<T> a, Nullable<T> b),
                    (std::move(a), std::move(b)))
COIL_LAMBDA_ADAPTER(util::function, Supplier, class T, T, Nullable<T>, get, (), ())
COIL_LAMBDA_ADAPTER(util::function, Consumer, class T, T, void, accept, (Nullable<T> t), (std::move(t)))
COIL_LAMBDA_ADAPTER(util::function, BiConsumer, class T COIL_COMMA class U, T COIL_COMMA U, void, accept,
                    (Nullable<T> t, Nullable<U> u), (std::move(t), std::move(u)))
COIL_LAMBDA_ADAPTER(util::function, Function, class T COIL_COMMA class R, T COIL_COMMA R, Nullable<R>, apply,
                    (Nullable<T> t), (std::move(t)))
COIL_LAMBDA_ADAPTER(util::function, BiFunction, class T COIL_COMMA class U COIL_COMMA class R,
                    T COIL_COMMA U COIL_COMMA R, Nullable<R>, apply, (Nullable<T> t, Nullable<U> u),
                    (std::move(t), std::move(u)))
COIL_LAMBDA_ADAPTER(util::function, Predicate, class T, T, Nullable<Boolean>, test, (Nullable<T> t), (std::move(t)))

#undef COIL_LAMBDA_ADAPTER
#undef COIL_COMMA

// ---- Default methods --------------------------------------------------------------

namespace util {

template <class T>
Nullable<Comparator<T>> Comparator<T>::reversed() {
    Nullable<Comparator<T>> self(*this);
    return Comparator_coil_lambda<T>("coil.util.Comparator", [self](Nullable<T> a, Nullable<T> b) mutable {
        return self.get("comparator").compare(std::move(b), std::move(a));
    });
}

template <class T>
Nullable<Comparator<T>> Comparator<T>::thenComparing(Nullable<Comparator<T>> other) {
    other.get("other"); // NullPointerException now, as in Java
    Nullable<Comparator<T>> self(*this);
    return Comparator_coil_lambda<T>("coil.util.Comparator",
                                     [self, other](Nullable<T> a, Nullable<T> b) mutable -> Nullable<Int> {
                                         Int r = self.get("comparator").compare(a, b).get("compare()");
                                         if (r != 0) return r;
                                         return other.get("other").compare(std::move(a), std::move(b));
                                     });
}

namespace function {
template <class T>
Nullable<Predicate<T>> Predicate<T>::negate() {
    Nullable<Predicate<T>> self(*this);
    return Predicate_coil_lambda<T>("coil.util.function.Predicate", [self](Nullable<T> t) mutable {
        return Nullable<Boolean>(!self.get("predicate").test(std::move(t)).get("test()"));
    });
}
} // namespace function
} // namespace util

namespace rt {

// a.compareTo(b) of a project class implementing Comparable, for sort().
template <class T>
inline int compare_to(T &a, const T &b) {
    Int c = a.compareTo(Nullable<T>(b)).get("compareTo()");
    return c < 0 ? -1 : c > 0 ? 1 : 0;
}

// Calls a Comparator, for sort(Comparator).
template <class T>
inline int compare_with(util::Comparator<T> &cmp, const Nullable<T> &a, const Nullable<T> &b) {
    Int c = cmp.compare(a, b).get("compare()");
    return c < 0 ? -1 : c > 0 ? 1 : 0;
}

} // namespace rt
} // namespace coil
