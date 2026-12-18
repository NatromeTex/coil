// coil.util.Optional (java.util.Optional): a value that may be absent.
// Included by <coil/runtime.hpp> after the collections.
#pragma once

#include <coil/runtime.hpp>

namespace coil {
namespace util {

template <class T>
class Optional : public Object {
public:
    Optional() = default; // empty

    static Nullable<Optional> of(const Nullable<T> &v) {
        if (v.is_null()) throw Panic("NullPointerException: Optional.of() argument is null");
        return make(v);
    }
    static Nullable<Optional> ofNullable(const Nullable<T> &v) { return make(v); }
    static Nullable<Optional> empty() { return Optional(); }

    void coil_reparent_items(const void *old, void *now) { rt::reparent(v_, old, now); }
    Nullable<Boolean> isPresent() { return !v_.is_null(); }
    Nullable<Boolean> isEmpty() { return v_.is_null(); }

    Nullable<T> get() { return orElseThrow(); }
    Nullable<T> orElseThrow() {
        if (v_.is_null()) throw Panic("NoSuchElementException: No value present");
        return v_;
    }
    template <class X>
    Nullable<T> orElseThrow(Nullable<function::Supplier<X>> supplier) {
        if (v_.is_null()) throw rt::thrown(supplier.get("exceptionSupplier").get(), "exceptionSupplier.get()");
        return v_;
    }
    Nullable<T> orElse(const Nullable<T> &other) { return v_.is_null() ? other : v_; }
    Nullable<T> orElseGet(Nullable<function::Supplier<T>> supplier) {
        return v_.is_null() ? supplier.get("supplier").get() : v_;
    }

    void ifPresent(Nullable<function::Consumer<T>> action) {
        if (!v_.is_null()) action.get("action").accept(v_);
    }
    void ifPresentOrElse(Nullable<function::Consumer<T>> action, Nullable<lang::Runnable> otherwise) {
        if (v_.is_null()) otherwise.get("emptyAction").run();
        else action.get("action").accept(v_);
    }

    Nullable<Optional> filter(Nullable<function::Predicate<T>> test) {
        if (v_.is_null() || test.get("predicate").test(v_).get("test()")) return *this;
        return Optional();
    }
    template <class U>
    Nullable<Optional<U>> map(Nullable<function::Function<T, U>> f) {
        if (v_.is_null()) return Optional<U>();
        return Optional<U>::ofNullable(f.get("mapper").apply(v_));
    }
    template <class U>
    Nullable<Optional<U>> flatMap(Nullable<function::Function<T, Optional<U>>> f) {
        if (v_.is_null()) return Optional<U>();
        return f.get("mapper").apply(v_).get("mapper.apply()");
    }

    String coil_str() const { return v_.is_null() ? String("Optional.empty") : "Optional[" + rt::str(v_) + "]"; }
    bool coil_eq(const Optional &o) const { return rt::jeq(v_, o.v_); }
    Int coil_hash() const { return rt::jhash(v_); }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<Optional> &o) { return !o.is_null() && coil_eq(o.unchecked()); }

    // JSON: the value, or null.
    template <class W>
    void coil_json(W &w) {
        write(w, v_);
    }

private:
    static Optional make(const Nullable<T> &v) {
        Optional o;
        o.v_ = v;
        return o;
    }
    Nullable<T> v_;
};

} // namespace util
} // namespace coil
