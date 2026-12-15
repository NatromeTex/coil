// Coil arrays (T[]) and coil.util.Arrays. Included by <coil/runtime.hpp>
// after the collections.
//
// An array is a value, as every Coil object is: assigning one copies its
// elements. Its length is fixed when it is created. A new array of a builtin
// number type holds zeros (false for Boolean, '\0' for Char), as Java's
// primitive arrays do; arrays of String and of objects hold null. As in Java,
// toString() gives the type and identity ("Int[]@1f"), and equals() and
// hashCode() are the identity's; Arrays.toString and Arrays.equals look at
// the elements.
#pragma once

#include <coil/runtime.hpp>

#include <algorithm>
#include <utility>
#include <vector>

namespace coil {
namespace lang {

template <class T>
class Array;

} // namespace lang

namespace rt {

template <class T>
struct is_array : std::false_type {};
template <class T>
struct is_array<lang::Array<T>> : std::true_type {};

// "Int", "Int[]", "pkg.Point[]": an element type's name for "Int[]@1f".
template <class T>
String array_elem_name() {
    if constexpr (is_array<T>::value) {
        return array_elem_name<typename T::value_type>() + "[]";
    } else {
        return class_name_of<T>();
    }
}

// The value a new array's elements start with.
template <class T>
Nullable<T> array_zero() {
    if constexpr (std::is_same_v<T, Int> || std::is_same_v<T, Double> || std::is_same_v<T, Float> ||
                  std::is_same_v<T, Boolean> || std::is_same_v<T, Char>) {
        return T{};
    } else {
        return null;
    }
}

[[noreturn]] inline void array_index_error(Int index, std::size_t length) {
    throw Panic("ArrayIndexOutOfBoundsException: Index " + str(index) + " out of bounds for length " +
                str(static_cast<Int>(length)));
}

inline std::size_t array_size(Int n) {
    if (n < 0) throw Panic("NegativeArraySizeException: " + str(n));
    return static_cast<std::size_t>(n);
}

} // namespace rt

namespace lang {

template <class T>
class Array : public Object {
public:
    using value_type = T;
    using Elem = Nullable<T>;

    Array() = default;
    explicit Array(Int n) : items_(rt::array_size(n), rt::array_zero<T>()), length(static_cast<Int>(items_.size())) {}
    explicit Array(std::vector<Elem> items) : items_(std::move(items)), length(static_cast<Int>(items_.size())) {}
    Array(const Array &o) : Object(o), items_(o.items_), length(o.length) {}
    Array(Array &&o) noexcept : Object(std::move(o)), items_(std::move(o.items_)), length(o.length) {}
    Array &operator=(const Array &o) {
        if (this != &o) {
            Object::operator=(o);
            items_ = o.items_;
            length = o.length;
        }
        return *this;
    }
    Array &operator=(Array &&o) noexcept {
        if (this != &o) {
            Object::operator=(std::move(o));
            items_ = std::move(o.items_);
            length = o.length;
        }
        return *this;
    }

    // new T[]{a, b, c} and {a, b, c}
    template <class... A>
    static Array coil_of(A &&...a) {
        std::vector<Elem> items;
        items.reserve(sizeof...(A));
        (items.push_back(Elem(std::forward<A>(a))), ...);
        return Array(std::move(items));
    }

    // a[i], to read or assign.
    Elem &coil_ref(const Nullable<Int> &index) {
        Int i = index.get("index");
        if (i < 0 || static_cast<std::size_t>(i) >= items_.size()) rt::array_index_error(i, items_.size());
        return items_[static_cast<std::size_t>(i)];
    }

    // Cursor protocol (for-each): an array never changes its length.
    std::size_t coil_count() const { return items_.size(); }
    const Elem &coil_at(std::size_t i) const { return items_[i]; }
    std::uint64_t coil_mods() const { return 0; }
    const std::vector<Elem> &coil_items() const { return items_; }
    std::vector<Elem> &coil_items_mut() { return items_; }

    String coil_str() const {
        return rt::array_elem_name<T>() + "[]@" + rt::hex(static_cast<Int>(identity()));
    }
    Int coil_hash() const { return static_cast<Int>(identity()); }
    bool coil_eq(const Array &o) const { return identity() == o.identity(); }

    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    template <class U>
    Nullable<Boolean> equals(const U &o) {
        return rt::view(o).object() == static_cast<const void *>(static_cast<const Object *>(this));
    }
    Nullable<Array> clone() { return Array(items_); }

private:
    std::vector<Elem> items_;

public:
    Nullable<Int> length = Int(0); // final: sema refuses assignments
};

} // namespace lang

namespace rt {

// a[i]: the element itself.
template <class A>
auto &array_at(A &&a, const Nullable<Int> &index) {
    return const_cast<std::decay_t<A> &>(a).coil_ref(index);
}

// new T[n], new T[n][m], new T[n][]: arrays inside are created for each
// given length; the rest stay null.
template <class T>
lang::Array<T> new_array(Int n) {
    return lang::Array<T>(n);
}
template <class T, class... R>
lang::Array<T> new_array(Int n, Int m, R... rest) {
    static_assert(is_array<T>::value, "one length per dimension");
    lang::Array<T> a(n);
    for (auto &e : a.coil_items_mut()) e = new_array<typename T::value_type>(m, rest...);
    return a;
}

template <class T>
lang::Array<T> new_array_n(const Nullable<Int> &n) {
    return new_array<T>(n.get("array length"));
}
template <class T, class... R>
lang::Array<T> new_array_n(const Nullable<Int> &n, const R &...rest) {
    Int first = n.get("array length");
    (void)array_size(first);
    ((void)array_size(rest.get("array length")), ...); // NegativeArraySizeException before creating any
    return new_array<T>(first, rest.get("array length")...);
}

} // namespace rt

namespace util {

// coil.util.Arrays. The arrays it changes (sort, fill) are changed in place.
class Arrays {
public:
    template <class A>
    static Nullable<String> toString(const A &a) {
        const auto *arr = get(a);
        if (!arr) return String("null");
        String s = "[";
        bool first = true;
        for (const auto &e : arr->coil_items()) {
            if (!first) s += ", ";
            first = false;
            s += rt::str(e);
        }
        return s + "]";
    }

    template <class A>
    static Nullable<String> deepToString(const A &a) {
        const auto *arr = get(a);
        if (!arr) return String("null");
        String s = "[";
        bool first = true;
        for (const auto &e : arr->coil_items()) {
            if (!first) s += ", ";
            first = false;
            using E = typename std::decay_t<decltype(*arr)>::value_type;
            if constexpr (rt::is_array<E>::value) {
                s += deepToString(e).unchecked();
            } else {
                s += rt::str(e);
            }
        }
        return s + "]";
    }

    template <class A>
    static void sort(A &&a) {
        auto &items = items_of(a, "sort() argument");
        std::stable_sort(items.begin(), items.end(), [](const auto &x, const auto &y) {
            return rt::jcmp(x.get("array element"), y.get("array element")) < 0;
        });
    }
    template <class A, class C>
    static void sort(A &&a, const C &comparator) {
        auto &items = items_of(a, "sort() argument");
        if (rt::is_null(comparator)) {
            sort(a);
            return;
        }
        auto &cmp = const_cast<std::decay_t<decltype(rt::value(comparator))> &>(rt::value(comparator));
        std::stable_sort(items.begin(), items.end(), [&cmp](const auto &x, const auto &y) {
            return cmp.compare(x, y).get("compare()") < 0;
        });
    }

    template <class A, class V>
    static void fill(A &&a, const V &v) {
        auto &items = items_of(a, "fill() argument");
        for (auto &e : items) e = v;
    }

    template <class A>
    static auto asList(const A &a) {
        const auto &arr = deref(a, "asList() argument");
        util::List<typename std::decay_t<decltype(arr)>::value_type> l;
        for (const auto &e : arr.coil_items()) l.add(e);
        return Nullable<decltype(l)>(std::move(l));
    }

    template <class A>
    static auto copyOf(const A &a, const Nullable<Int> &length) {
        const auto &arr = deref(a, "copyOf() argument");
        using Arr = std::decay_t<decltype(arr)>;
        Arr out(length.get("length"));
        auto &dst = out.coil_items_mut();
        const auto &src = arr.coil_items();
        for (std::size_t i = 0; i < dst.size() && i < src.size(); i++) dst[i] = src[i];
        return Nullable<Arr>(std::move(out));
    }

    template <class A>
    static auto copyOfRange(const A &a, const Nullable<Int> &from, const Nullable<Int> &to) {
        const auto &arr = deref(a, "copyOfRange() argument");
        using Arr = std::decay_t<decltype(arr)>;
        Int f = from.get("from"), t = to.get("to");
        const auto &src = arr.coil_items();
        if (f < 0 || static_cast<std::size_t>(f) > src.size()) rt::array_index_error(f, src.size());
        if (f > t) throw Panic("IllegalArgumentException: " + rt::str(f) + " > " + rt::str(t));
        Arr out(t - f);
        auto &dst = out.coil_items_mut();
        for (std::size_t i = 0; i < dst.size() && static_cast<std::size_t>(f) + i < src.size(); i++) {
            dst[i] = src[static_cast<std::size_t>(f) + i];
        }
        return Nullable<Arr>(std::move(out));
    }

    template <class A, class B>
    static Nullable<Boolean> equals(const A &a, const B &b) {
        const auto *x = get(a);
        const auto *y = get(b);
        if (!x || !y) return !x && !y;
        const auto &xs = x->coil_items();
        const auto &ys = y->coil_items();
        if (xs.size() != ys.size()) return false;
        for (std::size_t i = 0; i < xs.size(); i++) {
            if (!rt::jeq(xs[i], ys[i])) return false;
        }
        return true;
    }

    template <class A>
    static Nullable<Int> hashCode(const A &a) {
        const auto *x = get(a);
        if (!x) return Int(0);
        std::uint32_t h = 1;
        for (const auto &e : x->coil_items()) h = 31 * h + static_cast<std::uint32_t>(rt::jhash(e));
        return static_cast<Int>(static_cast<std::int32_t>(h));
    }

private:
    template <class T>
    static const lang::Array<T> *get(const Nullable<lang::Array<T>> &a) {
        return a.is_null() ? nullptr : &a.unchecked();
    }
    template <class T>
    static const lang::Array<T> *get(const lang::Array<T> &a) {
        return &a;
    }
    template <class T>
    static const T &deref(const Nullable<T> &a, const char *what) {
        return a.get(what);
    }
    template <class T>
    static const T &deref(const T &a, const char *) {
        return a;
    }
    template <class A>
    static auto &items_of(A &a, const char *what) {
        auto &arr = const_cast<std::decay_t<decltype(deref(a, what))> &>(deref(a, what));
        return arr.coil_items_mut();
    }
};

} // namespace util
} // namespace coil
