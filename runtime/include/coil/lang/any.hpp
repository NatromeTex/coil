// Coil's Object type (::coil::Any), views of values as Objects, and the
// runtime side of casts and instanceof. Included at the end of
// <coil/runtime.hpp>, after the collections (for jhash / jeq).
//
// An Object holds a copy of any Coil value with its type. Project classes
// define coil_equals(ObjView), so equals(Object) sees the argument itself;
// builtins and library classes compare with Java's equals for their type.
#pragma once

#include <coil/runtime.hpp>

namespace coil {

namespace rt {

template <class T>
struct is_nullable : std::false_type {};
template <class T, bool P>
struct is_nullable<Nullable<T, P>> : std::true_type {};

template <class T, class = void>
struct has_coil_equals : std::false_type {};
template <class T>
struct has_coil_equals<T, std::void_t<decltype(std::declval<T &>().coil_equals(std::declval<const ObjView &>()))>>
    : std::true_type {};

template <class T, class = void>
struct has_qualified_name : std::false_type {};
template <class T>
struct has_qualified_name<T, std::void_t<decltype(T::coil_qualified)>> : std::true_type {};

// The class name in ClassCastException messages.
template <class U>
const char *class_name_of() {
    if constexpr (std::is_same_v<U, Int>) return "Int";
    else if constexpr (std::is_same_v<U, Double>) return "Double";
    else if constexpr (std::is_same_v<U, Float>) return "Float";
    else if constexpr (std::is_same_v<U, Boolean>) return "Boolean";
    else if constexpr (std::is_same_v<U, Char>) return "Char";
    else if constexpr (std::is_same_v<U, String>) return "String";
    else if constexpr (has_qualified_name<U>::value) return U::coil_qualified;
    else return "Object";
}

template <class U>
constexpr bool is_builtin_value =
    std::is_same_v<U, Int> || std::is_same_v<U, Double> || std::is_same_v<U, Float> ||
    std::is_same_v<U, Boolean> || std::is_same_v<U, Char> || std::is_same_v<U, String>;

// The held value as JSON (<coil/web/web.hpp>).
template <class U>
void write_json(const void *p, web::JsonWriter &w);

// Operations on a held value of the exact type U (not a hierarchy object).
template <class U>
const AnyOps *value_ops() {
    static const AnyOps ops = {
        [](const void *) -> const std::type_info & { return typeid(U); },
        [](const void *) { return class_name_of<U>(); },
        [](const void *p) -> void * { return new U(*static_cast<const U *>(p)); },
        [](void *p) { delete static_cast<U *>(p); },
        [](const void *p) { return String(str(*static_cast<const U *>(p))); },
        [](const void *p) { return static_cast<Int>(jhash(*static_cast<const U *>(p))); },
        [](const void *p, const ObjView &o) -> bool {
            const U &u = *static_cast<const U *>(p);
            if constexpr (has_coil_equals<U>::value) {
                return const_cast<U &>(u).coil_equals(o);
            } else {
                const U *other = o.template as<U>();
                return other && jeq(u, *other);
            }
        },
        [](const void *p) -> const void * {
            if constexpr (is_builtin_value<U>) {
                return nullptr;
            } else {
                return static_cast<const Object *>(static_cast<const U *>(p));
            }
        },
        [](const void *) -> const Poly * { return nullptr; },
        write_json<U>,
    };
    return &ops;
}

// Operations on a hierarchy object, through its virtual methods. The held
// pointer is its Poly.
inline const AnyOps *poly_ops() {
    static const AnyOps ops = {
        [](const void *p) -> const std::type_info & { return typeid(*static_cast<const Poly *>(p)); },
        [](const void *p) { return static_cast<const Poly *>(p)->coil_class_name(); },
        [](const void *p) -> void * { return static_cast<const Poly *>(p)->coil_clone(); },
        [](void *p) { delete static_cast<Poly *>(p); },
        [](const void *p) { return const_cast<Poly *>(static_cast<const Poly *>(p))->coil_str(); },
        [](const void *p) { return const_cast<Poly *>(static_cast<const Poly *>(p))->coil_hash(); },
        [](const void *p, const ObjView &o) {
            return const_cast<Poly *>(static_cast<const Poly *>(p))->coil_equals(o);
        },
        [](const void *p) -> const void * { return &static_cast<const Poly *>(p)->coil_obj(); },
        [](const void *p) { return static_cast<const Poly *>(p); },
        write_json<Poly>,
    };
    return &ops;
}

template <class U>
ObjView view(const U &v) {
    if constexpr (std::is_same_v<U, NullT>) {
        return {};
    } else if constexpr (is_nullable<U>::value) {
        return v.is_null() ? ObjView{} : view(v.unchecked());
    } else if constexpr (std::is_same_v<U, Any>) {
        return v.view();
    } else if constexpr (std::is_base_of_v<Poly, U>) {
        return {static_cast<const Poly *>(&v), poly_ops()};
    } else {
        return {&v, value_ops<U>()};
    }
}

inline bool same_view(const ObjView &a, const ObjView &b) {
    if (a.is_null() || b.is_null()) return a.is_null() && b.is_null();
    const void *x = a.object(), *y = b.object();
    if (x || y) return x == y;
    return a.ops->type(a.p) == b.ops->type(b.p) && a.ops->equals(a.p, b);
}

inline Int jhash_any(const Any &a) { return a.coil_hash(); }

} // namespace rt

template <class T>
const T *ObjView::as() const {
    if (!p) return nullptr;
    if constexpr (std::is_base_of_v<Poly, T>) {
        const Poly *poly = ops->poly(p);
        return poly ? dynamic_cast<const T *>(poly) : nullptr;
    } else {
        return ops->type(p) == typeid(T) ? static_cast<const T *>(p) : nullptr;
    }
}

template <class U, class>
Any::Any(const U &v) : Any(rt::view(v)) {
    static_assert(!rt::is_nullable<U>::value, "a null Object is a null Nullable<Any>");
}

template <class U>
Nullable<Boolean> Any::equals(const U &o) {
    return coil_equals(rt::view(o));
}

namespace rt {

template <class Iface>
bool LambdaBase<Iface>::coil_equals(const ObjView &o) {
    return o.object() == static_cast<const void *>(static_cast<const Object *>(this));
}

// A viewed value as an Object argument (equals(Object) of a project class).
inline Nullable<Any> any_of(const ObjView &v) { return v.is_null() ? Nullable<Any>() : Nullable<Any>(Any(v)); }

// Object's methods on any value (a type parameter's, or an interface's).
template <class X>
Nullable<String> obj_to_string(const X &x) {
    ObjView v = view(x);
    return v.ops->str(v.p);
}
template <class X>
Nullable<Int> obj_hash_code(const X &x) {
    ObjView v = view(x);
    return v.ops->hash(v.p);
}
template <class X, class Y>
Nullable<Boolean> obj_equals(const X &x, const Y &y) {
    ObjView v = view(x);
    return v.ops->equals(v.p, view(y));
}

inline std::int32_t jhash(const Any &a) { return static_cast<std::int32_t>(a.coil_hash()); }
inline bool jeq(const Any &a, const Any &b) { return a.coil_eq(b); }

// ---- Casts and instanceof -----------------------------------------------------

[[noreturn]] inline void class_cast_error(const ObjView &v, const char *to) {
    throw Panic(String("ClassCastException: class ") + v.ops->name(v.p) + " cannot be cast to class " + to);
}

// x instanceof T: false for null.
template <class To, class X>
bool instance_of(const X &x) {
    return view(x).template as<To>() != nullptr;
}

// x instanceof T t: also sets the pattern variable.
template <class To, class X, bool P>
bool instance_match(const X &x, Nullable<To, P> &out) {
    const To *t = view(x).template as<To>();
    if (!t) return false;
    out = Nullable<To, P>(*t);
    return true;
}

// (T) x as a value: null stays null; another class throws ClassCastException.
template <class To, class X>
Nullable<To> cast(const X &x, const char *to) {
    ObjView v = view(x);
    if (v.is_null()) return null;
    const To *t = v.template as<To>();
    if (!t) class_cast_error(v, to);
    return Nullable<To>(*t);
}

// ((T) x).m(): the object x holds, as a T (null throws NullPointerException).
template <class To, class X>
To &cast_ref(X &&x, const char *what, const char *to) {
    const auto &obj = deref(x, what);
    ObjView v = view(obj);
    const To *t = v.template as<To>();
    if (!t) class_cast_error(v, to);
    return const_cast<To &>(*t);
}

// Numeric casts, with Java's rules: floating point to Int truncates toward
// zero, saturates, and maps NaN to 0.
template <class F>
inline Int float_to_int(F v) {
    if (v != v) return 0;
    if (v >= static_cast<F>(9.2233720368547758e18)) return std::numeric_limits<Int>::max();
    if (v <= static_cast<F>(-9.2233720368547758e18)) return std::numeric_limits<Int>::min();
    return static_cast<Int>(v);
}

template <class To, class From>
inline To num_cast(From v) {
    if constexpr (std::is_same_v<To, Int> && (std::is_same_v<From, Double> || std::is_same_v<From, Float>)) {
        return float_to_int(v);
    } else if constexpr (std::is_same_v<To, Char>) {
        if constexpr (std::is_same_v<From, Double> || std::is_same_v<From, Float>) {
            return static_cast<Char>(static_cast<std::uint32_t>(float_to_int(v)));
        } else {
            return static_cast<Char>(static_cast<std::uint32_t>(v));
        }
    } else {
        return static_cast<To>(v);
    }
}

} // namespace rt
} // namespace coil
