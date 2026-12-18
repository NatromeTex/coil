// coil.util collections: List, Set, Map (+ Map.Entry), Collection, Iterable.
// Included at the end of <coil/runtime.hpp>.
//
// Each collection is a value: copying one copies its elements. Elements are
// Nullable (Coil values may be null). Set and Map iterate in insertion order
// (Java's LinkedHashSet / LinkedHashMap) and hash with Java's hashCode rules,
// so printed output and hashCode() values match Java.
#pragma once

#include <coil/runtime.hpp>

#include <algorithm>
#include <cstring>
#include <unordered_map>
#include <vector>

namespace coil {
namespace rt {

// ---- Java hashCode / equals / compareTo for element types -----------------

inline std::int32_t jhash(Int v) {
    auto u = static_cast<std::uint64_t>(v);
    return static_cast<std::int32_t>(static_cast<std::uint32_t>(u ^ (u >> 32)));
}
inline std::uint64_t double_bits(Double d) {
    if (d != d) return 0x7ff8000000000000ULL; // canonical NaN, as Double.doubleToLongBits
    std::uint64_t b;
    std::memcpy(&b, &d, sizeof b);
    return b;
}
inline std::uint32_t float_bits(Float f) {
    if (f != f) return 0x7fc00000U;
    std::uint32_t b;
    std::memcpy(&b, &f, sizeof b);
    return b;
}
inline std::int32_t jhash(Double d) { return jhash(static_cast<Int>(double_bits(d))); }
inline std::int32_t jhash(Float f) { return static_cast<std::int32_t>(float_bits(f)); }
inline std::int32_t jhash(Boolean b) { return b ? 1231 : 1237; }
inline std::int32_t jhash(Char c) { return static_cast<std::int32_t>(c); }

// String.hashCode over UTF-16 code units, decoded from UTF-8.
inline std::int32_t jhash(const String &s) {
    std::uint32_t h = 0;
    auto unit = [&h](std::uint32_t u) { h = 31 * h + u; };
    for (std::size_t i = 0; i < s.size();) {
        auto c = static_cast<unsigned char>(s[i]);
        std::uint32_t cp;
        std::size_t len;
        if (c < 0x80) {
            cp = c, len = 1;
        } else if ((c & 0xE0) == 0xC0) {
            cp = c & 0x1F, len = 2;
        } else if ((c & 0xF0) == 0xE0) {
            cp = c & 0x0F, len = 3;
        } else {
            cp = c & 0x07, len = 4;
        }
        for (std::size_t k = 1; k < len && i + k < s.size(); k++) {
            cp = (cp << 6) | (static_cast<unsigned char>(s[i + k]) & 0x3F);
        }
        i += len;
        if (cp >= 0x10000) {
            cp -= 0x10000;
            unit(0xD800 + (cp >> 10));
            unit(0xDC00 + (cp & 0x3FF));
        } else {
            unit(cp);
        }
    }
    return static_cast<std::int32_t>(h);
}

template <class T, std::enable_if_t<std::is_base_of_v<Object, T> || std::is_base_of_v<Poly, T>, int> = 0>
inline std::int32_t jhash(const T &o) {
    return static_cast<std::int32_t>(const_cast<T &>(o).coil_hash());
}
inline std::int32_t jhash(const Any &a);

template <class T>
inline std::int32_t jhash(const Nullable<T> &n) {
    return n.is_null() ? 0 : jhash(n.unchecked());
}

inline bool jeq(Int a, Int b) { return a == b; }
inline bool jeq(Double a, Double b) { return double_bits(a) == double_bits(b); }
inline bool jeq(Float a, Float b) { return float_bits(a) == float_bits(b); }
inline bool jeq(Boolean a, Boolean b) { return a == b; }
inline bool jeq(Char a, Char b) { return a == b; }
inline bool jeq(const String &a, const String &b) { return a == b; }

// equals(): a hierarchy object's equals(Object) is virtual; other classes
// have coil_eq for their own type.
template <class T, std::enable_if_t<std::is_base_of_v<Object, T> || std::is_base_of_v<Poly, T>, int> = 0>
inline bool jeq(const T &a, const T &b) {
    if constexpr (std::is_base_of_v<Poly, T>) {
        return const_cast<T &>(a).coil_equals(view(b));
    } else {
        return const_cast<T &>(a).coil_eq(b);
    }
}
inline bool jeq(const Any &a, const Any &b);

template <class T>
inline bool jeq(const Nullable<T> &a, const Nullable<T> &b) {
    if (a.is_null() || b.is_null()) return a.is_null() && b.is_null();
    return jeq(a.unchecked(), b.unchecked());
}

// compareTo, for sort(): natural order of the builtin types.
inline int jcmp(Int a, Int b) { return a < b ? -1 : a > b ? 1 : 0; }
inline int jcmp(Double a, Double b) { // Double.compare: -0.0 < 0.0, NaN last
    if (a < b) return -1;
    if (a > b) return 1;
    auto x = static_cast<Int>(double_bits(a)), y = static_cast<Int>(double_bits(b));
    return x == y ? 0 : x < y ? -1 : 1;
}
inline int jcmp(Float a, Float b) { return jcmp(static_cast<Double>(a), static_cast<Double>(b)); }
inline int jcmp(Boolean a, Boolean b) { return a == b ? 0 : a ? 1 : -1; }
inline int jcmp(Char a, Char b) { return a < b ? -1 : a > b ? 1 : 0; }
inline int jcmp(const String &a, const String &b) { return a.compare(b) < 0 ? -1 : a == b ? 0 : 1; }

// Library classes with a natural order (Date, Instant, ...) define coil_cmp.
template <class T, class = decltype(std::declval<const T &>().coil_cmp(std::declval<const T &>()))>
inline int jcmp(const T &a, const T &b) {
    Int c = a.coil_cmp(b);
    return c < 0 ? -1 : c > 0 ? 1 : 0;
}

// Project classes implementing Comparable<T>: their compareTo.
template <class T, std::enable_if_t<std::is_base_of_v<lang::Comparable<T>, T>, int> = 0>
inline int jcmp(const T &a, const T &b) {
    return compare_to(const_cast<T &>(a), b);
}

// x.compareTo(y) where x's type is a type parameter bounded by Comparable:
// the builtins compare naturally, classes call their compareTo.
template <class T>
inline Nullable<Int> comparable_compare(const T &a, const Nullable<T> &b) {
    if constexpr (std::is_base_of_v<Poly, T>) {
        return const_cast<T &>(a).compareTo(b);
    } else {
        return static_cast<Int>(jcmp(a, b.get("compareTo() argument")));
    }
}

template <class U>
const char *class_name_of(); // <coil/lang/any.hpp>

// Does T have a natural order (a jcmp)?
template <class T, class = void>
struct has_natural_order : std::false_type {};
template <class T>
struct has_natural_order<T, std::void_t<decltype(jcmp(std::declval<const T &>(), std::declval<const T &>()))>>
    : std::true_type {};

[[noreturn]] inline void index_error(Int index, std::size_t length) {
    throw Panic("IndexOutOfBoundsException: Index " + str(index) + " out of bounds for length " +
                str(static_cast<Int>(length)));
}

inline std::size_t check_index(const Nullable<Int> &i, std::size_t length, bool inclusive = false) {
    Int v = i.get("index");
    if (v < 0 || static_cast<std::size_t>(v) > length || (!inclusive && static_cast<std::size_t>(v) == length)) {
        index_error(v, length);
    }
    return static_cast<std::size_t>(v);
}

} // namespace rt

namespace util {

// ---- Iterable / Collection ------------------------------------------------
// Supertypes. A List or Set passed as one is copied into it (value semantics),
// keeping the elements in iteration order.

template <class T>
class Iterable : public Object {
public:
    using Elem = Nullable<T>;

    // Cursor protocol (for-each) and element access for the other classes.
    std::size_t coil_count() const { return items_.size(); }
    const Elem &coil_at(std::size_t i) const { return items_[i]; }
    std::uint64_t coil_mods() const { return mods_; }
    const std::vector<Elem> &coil_items() const { return items_; }
    void coil_reparent_items(const void *old, void *now) {
        for (auto &e : items_) rt::reparent(e, old, now);
    }

    // [a, b, c]
    String coil_str() const {
        String s = "[";
        for (std::size_t i = 0; i < items_.size(); i++) {
            if (i) s += ", ";
            s += rt::str(items_[i]);
        }
        return s + "]";
    }
    bool coil_eq(const Iterable &o) const {
        if (items_.size() != o.items_.size()) return false;
        for (std::size_t i = 0; i < items_.size(); i++) {
            if (!rt::jeq(items_[i], o.items_[i])) return false;
        }
        return true;
    }
    Int coil_hash() const { // List.hashCode
        std::uint32_t h = 1;
        for (const auto &e : items_) h = 31 * h + static_cast<std::uint32_t>(rt::jhash(e));
        return static_cast<std::int32_t>(h);
    }

    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<Iterable> &o) { return !o.is_null() && coil_eq(o.unchecked()); }

    // forEach(action): each element in order; ConcurrentModificationException
    // if the action changes the collection structurally (ArrayList's rule).
    void forEach(const Nullable<function::Consumer<T>> &action) {
        auto &f = const_cast<function::Consumer<T> &>(action.get("action"));
        std::uint64_t mods = mods_;
        for (std::size_t i = 0; i < items_.size() && mods_ == mods; i++) f.accept(items_[i]);
        if (mods_ != mods) throw Panic("ConcurrentModificationException");
    }

protected:
    std::vector<Elem> items_;
    std::uint64_t mods_ = 0; // structural changes, for ConcurrentModificationException

    std::ptrdiff_t index_of(const Elem &x) const {
        for (std::size_t i = 0; i < items_.size(); i++) {
            if (rt::jeq(items_[i], x)) return static_cast<std::ptrdiff_t>(i);
        }
        return -1;
    }
};

template <class T>
class Collection : public Iterable<T> {
public:
    using Elem = Nullable<T>;

    Collection() = default;
    static Collection coil_from(std::vector<Elem> items) {
        Collection c;
        c.items_ = std::move(items);
        return c;
    }

    Nullable<Int> size() { return static_cast<Int>(this->items_.size()); }
    Nullable<Boolean> isEmpty() { return this->items_.empty(); }
    Nullable<Boolean> contains(const Elem &x) { return this->index_of(x) >= 0; }
    Nullable<Boolean> equals(const Nullable<Collection> &o) { return !o.is_null() && this->coil_eq(o.unchecked()); }
};

// ---- List -----------------------------------------------------------------

template <class T>
class List : public Collection<T> {
public:
    using Elem = Nullable<T>;

    List() = default;
    explicit List(const Nullable<Collection<T>> &c) { this->items_ = c.get("collection").coil_items(); }

    // The trailing arguments of a varargs call: f(1, 2, 3).
    template <class... A>
    static List coil_of(const A &...a) {
        List l;
        l.items_.reserve(sizeof...(A));
        (l.items_.push_back(Elem(a)), ...);
        return l;
    }

    // List.of(a, b, ...): rejects null elements, as in Java.
    static Nullable<List> of(const Nullable<List> &xs) {
        const List &l = xs.get("elements");
        for (const auto &e : l.items_) {
            if (e.is_null()) throw Panic("NullPointerException: List.of() element is null");
        }
        return l;
    }

    Nullable<T> get(const Nullable<Int> &i) { return this->items_[rt::check_index(i, this->items_.size())]; }

    Nullable<T> set(const Nullable<Int> &i, const Elem &x) {
        auto k = rt::check_index(i, this->items_.size());
        Elem old = this->items_[k];
        this->items_[k] = x;
        return old;
    }

    Nullable<Boolean> add(const Elem &x) {
        this->items_.push_back(x);
        this->mods_++;
        return true;
    }

    void add(const Nullable<Int> &i, const Elem &x) {
        auto k = rt::check_index(i, this->items_.size(), true);
        this->items_.insert(this->items_.begin() + static_cast<std::ptrdiff_t>(k), x);
        this->mods_++;
    }

    Nullable<T> remove(const Nullable<Int> &i) {
        auto k = rt::check_index(i, this->items_.size());
        Elem old = this->items_[k];
        this->items_.erase(this->items_.begin() + static_cast<std::ptrdiff_t>(k));
        this->mods_++;
        return old;
    }

    Nullable<Int> indexOf(const Elem &x) { return static_cast<Int>(this->index_of(x)); }

    Nullable<Int> lastIndexOf(const Elem &x) {
        for (std::size_t i = this->items_.size(); i-- > 0;) {
            if (rt::jeq(this->items_[i], x)) return static_cast<Int>(i);
        }
        return Int(-1);
    }

    void clear() {
        this->items_.clear();
        this->mods_++;
    }

    Nullable<Boolean> addAll(const Nullable<Collection<T>> &c) {
        const auto &src = c.get("collection").coil_items();
        std::vector<Elem> copy = src; // a list may add itself
        this->items_.insert(this->items_.end(), copy.begin(), copy.end());
        this->mods_++;
        return !copy.empty();
    }

    // A copy of [from, to) (value semantics: not a view).
    Nullable<List> subList(const Nullable<Int> &from, const Nullable<Int> &to) {
        Int f = from.get("fromIndex"), t = to.get("toIndex");
        auto n = static_cast<Int>(this->items_.size());
        if (f < 0) throw Panic("IndexOutOfBoundsException: fromIndex = " + rt::str(f));
        if (t > n) throw Panic("IndexOutOfBoundsException: toIndex = " + rt::str(t));
        if (f > t) {
            throw Panic("IllegalArgumentException: fromIndex(" + rt::str(f) + ") > toIndex(" + rt::str(t) + ")");
        }
        List l;
        l.items_.assign(this->items_.begin() + f, this->items_.begin() + t);
        return l;
    }

    // removeIf(filter): tests every element first, then removes the matches.
    Nullable<Boolean> removeIf(const Nullable<function::Predicate<T>> &filter) {
        auto &f = const_cast<function::Predicate<T> &>(filter.get("filter"));
        std::uint64_t mods = this->mods_;
        std::vector<bool> drop(this->items_.size());
        bool any = false;
        for (std::size_t i = 0; i < drop.size(); i++) {
            drop[i] = f.test(this->items_[i]).get("test()");
            if (this->mods_ != mods) throw Panic("ConcurrentModificationException");
            any = any || drop[i];
        }
        if (!any) return false;
        std::vector<Elem> kept;
        for (std::size_t i = 0; i < drop.size(); i++) {
            if (!drop[i]) kept.push_back(std::move(this->items_[i]));
        }
        this->items_ = std::move(kept);
        this->mods_++;
        return true;
    }

    // sort(c): stable, by the comparator; a null comparator means natural order.
    void sort(const Nullable<Comparator<T>> &c) {
        if (c.is_null()) {
            if constexpr (rt::has_natural_order<T>::value) {
                sort();
                return;
            } else {
                // Java: the elements are cast to Comparable.
                if (this->items_.size() < 2) return;
                throw Panic(String("ClassCastException: class ") + rt::class_name_of<T>() +
                            " cannot be cast to class Comparable");
            }
        }
        auto &cmp = const_cast<Comparator<T> &>(c.unchecked());
        std::uint64_t mods = this->mods_;
        std::vector<Elem> copy = this->items_;
        std::stable_sort(copy.begin(), copy.end(),
                         [&](const Elem &a, const Elem &b) { return rt::compare_with(cmp, a, b) < 0; });
        if (this->mods_ != mods) throw Panic("ConcurrentModificationException");
        this->items_ = std::move(copy);
        this->mods_++;
    }

    // Natural order; stable. A null element throws NullPointerException.
    void sort() {
        std::stable_sort(this->items_.begin(), this->items_.end(), [](const Elem &a, const Elem &b) {
            if (a.is_null() || b.is_null()) throw Panic("NullPointerException: sort() element is null");
            return rt::jcmp(a.unchecked(), b.unchecked()) < 0;
        });
        this->mods_++;
    }

    Nullable<Boolean> equals(const Nullable<List> &o) { return !o.is_null() && this->coil_eq(o.unchecked()); }
};

// ---- Set ------------------------------------------------------------------

template <class T>
class Set : public Collection<T> {
public:
    using Elem = Nullable<T>;

    Set() = default;
    explicit Set(const Nullable<Collection<T>> &c) {
        for (const auto &e : c.get("collection").coil_items()) insert(e);
    }

    // Set.of(a, b, ...): rejects nulls and duplicates, as in Java.
    static Nullable<Set> of(const Nullable<List<T>> &xs) {
        Set s;
        for (const auto &e : xs.get("elements").coil_items()) {
            if (e.is_null()) throw Panic("NullPointerException: Set.of() element is null");
            if (!s.insert(e)) throw Panic("IllegalArgumentException: duplicate element: " + rt::str(e));
        }
        return s;
    }

    Nullable<Boolean> add(const Elem &x) { return insert(x); }

    Nullable<Boolean> remove(const Elem &x) {
        auto i = find(x);
        if (i < 0) return false;
        this->items_.erase(this->items_.begin() + i);
        reindex();
        this->mods_++;
        return true;
    }

    Nullable<Boolean> contains(const Elem &x) { return find(x) >= 0; }

    Nullable<Boolean> removeIf(const Nullable<function::Predicate<T>> &filter) {
        auto &f = const_cast<function::Predicate<T> &>(filter.get("filter"));
        std::uint64_t mods = this->mods_;
        std::vector<Elem> kept;
        bool any = false;
        for (std::size_t i = 0; i < this->items_.size(); i++) {
            bool d = f.test(this->items_[i]).get("test()");
            if (this->mods_ != mods) throw Panic("ConcurrentModificationException");
            if (d) any = true;
            else kept.push_back(this->items_[i]);
        }
        if (!any) return false;
        this->items_ = std::move(kept);
        reindex();
        this->mods_++;
        return true;
    }

    void clear() {
        this->items_.clear();
        index_.clear();
        this->mods_++;
    }

    Nullable<Boolean> addAll(const Nullable<Collection<T>> &c) {
        std::vector<Elem> copy = c.get("collection").coil_items();
        bool changed = false;
        for (const auto &e : copy) changed = insert(e) || changed;
        return changed;
    }

    // Sets are equal when they have the same elements, in any order.
    bool coil_eq(const Set &o) const {
        if (this->items_.size() != o.items_.size()) return false;
        for (const auto &e : this->items_) {
            if (o.find(e) < 0) return false;
        }
        return true;
    }
    Int coil_hash() const { // Set.hashCode: sum of the element hashes
        std::uint32_t h = 0;
        for (const auto &e : this->items_) h += static_cast<std::uint32_t>(rt::jhash(e));
        return static_cast<std::int32_t>(h);
    }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<Set> &o) { return !o.is_null() && coil_eq(o.unchecked()); }

    bool insert(const Elem &x) {
        if (find(x) >= 0) return false;
        index_[rt::jhash(x)].push_back(this->items_.size());
        this->items_.push_back(x);
        this->mods_++;
        return true;
    }

    std::ptrdiff_t find(const Elem &x) const {
        auto it = index_.find(rt::jhash(x));
        if (it == index_.end()) return -1;
        for (std::size_t i : it->second) {
            if (rt::jeq(this->items_[i], x)) return static_cast<std::ptrdiff_t>(i);
        }
        return -1;
    }

private:
    std::unordered_map<std::int32_t, std::vector<std::size_t>> index_;

    void reindex() {
        index_.clear();
        for (std::size_t i = 0; i < this->items_.size(); i++) index_[rt::jhash(this->items_[i])].push_back(i);
    }
};

// ---- Map ------------------------------------------------------------------

template <class K, class V>
class MapEntry : public Object {
public:
    MapEntry() = default;
    MapEntry(Nullable<K> k, Nullable<V> v) : key_(std::move(k)), value_(std::move(v)) {}

    Nullable<K> getKey() { return key_; }
    Nullable<V> getValue() { return value_; }

    const Nullable<K> &coil_key() const { return key_; }
    const Nullable<V> &coil_value() const { return value_; }
    void coil_set(Nullable<V> v) { value_ = std::move(v); }
    void coil_reparent_value(const void *old, void *now) { rt::reparent(value_, old, now); }

    String coil_str() const { return rt::str(key_) + "=" + rt::str(value_); }
    bool coil_eq(const MapEntry &o) const { return rt::jeq(key_, o.key_) && rt::jeq(value_, o.value_); }
    Int coil_hash() const { return rt::jhash(key_) ^ rt::jhash(value_); }

    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<MapEntry> &o) { return !o.is_null() && coil_eq(o.unchecked()); }

private:
    Nullable<K> key_;
    Nullable<V> value_;
};

template <class K, class V>
class Map : public Object {
public:
    using Entry = MapEntry<K, V>;

    Map() = default;
    explicit Map(const Nullable<Map> &m) : Map(m.get("map")) {}

    // Map.of(k1, v1, ...): rejects nulls and duplicate keys, as in Java.
    template <class... A>
    static Nullable<Map> of(const A &...a) {
        Map m;
        m.put_pairs(a...);
        return m;
    }

    Nullable<Int> size() { return static_cast<Int>(entries_.size()); }
    Nullable<Boolean> isEmpty() { return entries_.empty(); }

    const std::vector<Entry> &coil_entries() const { return entries_; }
    void coil_reparent_items(const void *old, void *now) {
        for (auto &e : entries_) e.coil_reparent_value(old, now);
    }

    Nullable<V> get(const Nullable<K> &k) {
        auto i = find(k);
        return i < 0 ? Nullable<V>() : entries_[static_cast<std::size_t>(i)].coil_value();
    }

    Nullable<V> getOrDefault(const Nullable<K> &k, const Nullable<V> &fallback) {
        auto i = find(k);
        return i < 0 ? fallback : entries_[static_cast<std::size_t>(i)].coil_value();
    }

    // Returns the previous value, or null.
    Nullable<V> put(const Nullable<K> &k, const Nullable<V> &v) {
        auto i = find(k);
        if (i >= 0) {
            Entry &e = entries_[static_cast<std::size_t>(i)];
            Nullable<V> old = e.coil_value();
            e.coil_set(v);
            return old;
        }
        index_[rt::jhash(k)].push_back(entries_.size());
        entries_.emplace_back(k, v);
        mods_++;
        return Nullable<V>();
    }

    Nullable<V> putIfAbsent(const Nullable<K> &k, const Nullable<V> &v) {
        auto i = find(k);
        if (i >= 0 && !entries_[static_cast<std::size_t>(i)].coil_value().is_null()) {
            return entries_[static_cast<std::size_t>(i)].coil_value();
        }
        return put(k, v);
    }

    Nullable<V> remove(const Nullable<K> &k) {
        auto i = find(k);
        if (i < 0) return Nullable<V>();
        Nullable<V> old = entries_[static_cast<std::size_t>(i)].coil_value();
        entries_.erase(entries_.begin() + i);
        reindex();
        mods_++;
        return old;
    }

    Nullable<Boolean> containsKey(const Nullable<K> &k) { return find(k) >= 0; }

    Nullable<Boolean> containsValue(const Nullable<V> &v) {
        for (const auto &e : entries_) {
            if (rt::jeq(e.coil_value(), v)) return true;
        }
        return false;
    }

    // Copies (value semantics: not views of the map).
    Nullable<Set<K>> keySet() {
        Set<K> s;
        for (const auto &e : entries_) s.insert(e.coil_key());
        return s;
    }
    Nullable<Collection<V>> values() {
        std::vector<Nullable<V>> vs;
        vs.reserve(entries_.size());
        for (const auto &e : entries_) vs.push_back(e.coil_value());
        return Collection<V>::coil_from(std::move(vs));
    }
    Nullable<Set<Entry>> entrySet() {
        Set<Entry> s;
        for (const auto &e : entries_) s.insert(e);
        return s;
    }

    // forEach((k, v) -> ...): each entry in order (HashMap's rule for changes).
    void forEach(const Nullable<function::BiConsumer<K, V>> &action) {
        auto &f = const_cast<function::BiConsumer<K, V> &>(action.get("action"));
        std::uint64_t mods = mods_;
        for (std::size_t i = 0; i < entries_.size() && mods_ == mods; i++) {
            f.accept(entries_[i].coil_key(), entries_[i].coil_value());
        }
        if (mods_ != mods) throw Panic("ConcurrentModificationException");
    }

    void clear() {
        entries_.clear();
        index_.clear();
        mods_++;
    }

    void putAll(const Nullable<Map> &m) {
        std::vector<Entry> copy = m.get("map").entries_;
        for (const auto &e : copy) put(e.coil_key(), e.coil_value());
    }

    // {k1=v1, k2=v2}
    String coil_str() const {
        String s = "{";
        for (std::size_t i = 0; i < entries_.size(); i++) {
            if (i) s += ", ";
            s += entries_[i].coil_str();
        }
        return s + "}";
    }
    bool coil_eq(const Map &o) const {
        if (entries_.size() != o.entries_.size()) return false;
        for (const auto &e : entries_) {
            auto i = o.find(e.coil_key());
            if (i < 0 || !rt::jeq(o.entries_[static_cast<std::size_t>(i)].coil_value(), e.coil_value())) return false;
        }
        return true;
    }
    Int coil_hash() const {
        std::uint32_t h = 0;
        for (const auto &e : entries_) h += static_cast<std::uint32_t>(e.coil_hash());
        return static_cast<std::int32_t>(h);
    }

    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<Map> &o) { return !o.is_null() && coil_eq(o.unchecked()); }

private:
    std::vector<Entry> entries_;
    std::unordered_map<std::int32_t, std::vector<std::size_t>> index_;
    std::uint64_t mods_ = 0;

    std::ptrdiff_t find(const Nullable<K> &k) const {
        auto it = index_.find(rt::jhash(k));
        if (it == index_.end()) return -1;
        for (std::size_t i : it->second) {
            if (rt::jeq(entries_[i].coil_key(), k)) return static_cast<std::ptrdiff_t>(i);
        }
        return -1;
    }

    void reindex() {
        index_.clear();
        for (std::size_t i = 0; i < entries_.size(); i++) index_[rt::jhash(entries_[i].coil_key())].push_back(i);
    }

    void put_pairs() {}
    template <class KA, class VA, class... R>
    void put_pairs(const KA &k, const VA &v, const R &...rest) {
        Nullable<K> key(k);
        Nullable<V> value(v);
        if (key.is_null() || value.is_null()) throw Panic("NullPointerException: Map.of() key or value is null");
        if (find(key) >= 0) throw Panic("IllegalArgumentException: duplicate key: " + rt::str(key));
        put(key, value);
        put_pairs(rest...);
    }
};

} // namespace util

namespace rt {

// ---- for-each ---------------------------------------------------------------

// The collection a for-each walks: a null one throws NullPointerException.
template <class T>
T &deref(Nullable<T> &n, const char *what) {
    return n.get(what);
}
template <class T>
const T &deref(const Nullable<T> &n, const char *what) {
    return n.get(what);
}
template <class T>
T &deref(T &v, const char *) {
    return v;
}

// Java's Iterator over a list: hasNext() is a size check; next() throws
// ConcurrentModificationException if the collection changed structurally.
template <class C>
class Cursor {
public:
    explicit Cursor(const C &c) : c_(c), mods_(c.coil_mods()) {}

    bool advance() {
        if (i_ >= c_.coil_count()) return false;
        if (c_.coil_mods() != mods_) throw Panic("ConcurrentModificationException");
        i_++;
        return true;
    }

    const auto &get() const { return c_.coil_at(i_ - 1); }

private:
    const C &c_;
    std::size_t i_ = 0;
    std::uint64_t mods_;
};

// main(List<String> args): the command-line arguments after the program name.
inline util::List<String> program_args(int argc, char **argv) {
    util::List<String> l;
    for (int i = 1; i < argc; i++) l.add(String(argv[i]));
    return l;
}

} // namespace rt
} // namespace coil
