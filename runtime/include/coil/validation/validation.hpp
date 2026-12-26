// coil.validation: Jakarta Bean Validation. The compiler checks where the
// constraints are and writes a coil_validate() for each class, which reports
// to a Walk what doesn't hold; this is what runs it, and the classes that
// describe the result. Included by <coil/runtime.hpp>.
#pragma once

#include <coil/runtime.hpp>
#include <coil/validation/regex.h>

#include <charconv>
#include <cstring>
#include <memory>
#include <vector>

namespace coil {
namespace validation {

class BindingResult;

// org.springframework.validation.FieldError
class FieldError : public Object {
public:
    FieldError() = default;
    FieldError(String object, String field, Nullable<Any> rejected, String code, String message)
        : object_(std::move(object)), field_(std::move(field)), rejected_(std::move(rejected)), code_(std::move(code)),
          message_(std::move(message)) {}

    Nullable<String> getObjectName() { return object_; }
    Nullable<String> getField() { return field_; }
    Nullable<Any> getRejectedValue() { return rejected_; }
    Nullable<String> getCode() { return code_; }
    Nullable<String> getDefaultMessage() { return message_; }

    String coil_str() const {
        return "Field error in object '" + object_ + "' on field '" + field_ + "': rejected value [" + rt::str(rejected_) +
               "]; default message [" + message_ + "]";
    }
    bool coil_eq(const FieldError &o) const { return coil_str() == o.coil_str() && code_ == o.code_; }
    Int coil_hash() const { return rt::jhash(coil_str()); }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<FieldError> &o) { return !o.is_null() && coil_eq(o.unchecked()); }
    template <class W>
    void coil_json(W &w) {
        w.begin_object();
        w.property("code", code_);
        w.property("defaultMessage", message_);
        w.property("field", field_);
        w.property("objectName", object_);
        w.property("rejectedValue", rejected_);
        w.end_object();
    }

private:
    friend class BindingResult;
    String object_, field_;
    Nullable<Any> rejected_;
    String code_, message_;
};

using Errors = std::vector<FieldError>;

// The errors of the exception that is being made into an object of its class:
// a field of MethodArgumentNotValidException (compiler/src/prelude.c) reads them.
inline const Errors *pending() { return static_cast<const Errors *>(rt::pending_details()); }

// org.springframework.validation.BindingResult
class BindingResult : public Object {
public:
    BindingResult() = default;
    BindingResult(String object, Errors errors) : object_(std::move(object)), errors_(std::move(errors)) {}
    static Nullable<BindingResult> pending() {
        const Errors *e = validation::pending();
        return e && !e->empty() ? BindingResult(e->front().object_, *e) : BindingResult();
    }

    Nullable<String> getObjectName() { return object_; }
    Nullable<Boolean> hasErrors() { return !errors_.empty(); }
    Nullable<Boolean> hasFieldErrors() { return !errors_.empty(); }
    Nullable<Boolean> hasFieldErrors(const Nullable<String> &field) { return !getFieldError(field).is_null(); }
    Nullable<Int> getErrorCount() { return Int(errors_.size()); }
    Nullable<Int> getFieldErrorCount() { return Int(errors_.size()); }
    Nullable<util::List<FieldError>> getAllErrors() { return getFieldErrors(); }
    Nullable<util::List<FieldError>> getFieldErrors() {
        util::List<FieldError> l;
        for (const FieldError &e : errors_) l.add(e);
        return l;
    }
    Nullable<util::List<FieldError>> getFieldErrors(const Nullable<String> &field) {
        const String &f = rt::need(field, "getFieldErrors() field is null");
        util::List<FieldError> l;
        for (const FieldError &e : errors_) {
            if (e.field_ == f) l.add(e);
        }
        return l;
    }
    Nullable<FieldError> getFieldError() { return errors_.empty() ? Nullable<FieldError>() : errors_.front(); }
    Nullable<FieldError> getFieldError(const Nullable<String> &field) {
        const String &f = rt::need(field, "getFieldError() field is null");
        for (const FieldError &e : errors_) {
            if (e.field_ == f) return e;
        }
        return null;
    }

    String coil_str() const {
        String s = "BindingResult: " + rt::str(Int(errors_.size())) + " errors";
        for (const FieldError &e : errors_) s += "\n" + e.coil_str();
        return s;
    }
    bool coil_eq(const BindingResult &o) const { return coil_str() == o.coil_str(); }
    Int coil_hash() const { return rt::jhash(coil_str()); }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<BindingResult> &o) { return !o.is_null() && coil_eq(o.unchecked()); }

private:
    String object_;
    Errors errors_;
};

// jakarta.validation.ConstraintViolation
class ConstraintViolation : public Object {
public:
    ConstraintViolation() = default;
    ConstraintViolation(String path, Nullable<Any> value, String message)
        : path_(std::move(path)), value_(std::move(value)), message_(std::move(message)) {}
    static Nullable<util::Set<ConstraintViolation>> pending() {
        util::Set<ConstraintViolation> s;
        if (const Errors *errors = validation::pending()) {
            for (FieldError e : *errors) {
                s.add(ConstraintViolation(e.getField().unchecked(), e.getRejectedValue(), e.getDefaultMessage().unchecked()));
            }
        }
        return s;
    }

    Nullable<String> getPropertyPath() { return path_; }
    Nullable<Any> getInvalidValue() { return value_; }
    Nullable<String> getMessage() { return message_; }

    String coil_str() const { return "ConstraintViolation{message='" + message_ + "', propertyPath=" + path_ + "}"; }
    bool coil_eq(const ConstraintViolation &o) const { return coil_str() == o.coil_str(); }
    Int coil_hash() const { return rt::jhash(coil_str()); }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<ConstraintViolation> &o) { return !o.is_null() && coil_eq(o.unchecked()); }

private:
    String path_;
    Nullable<Any> value_;
    String message_;
};

// ConstraintViolationException, thrown by @Validated components and by save().
struct Violated : Panic {
    Violated(const String &message, Errors errors)
        : Panic("ConstraintViolationException: " + message), errors(std::make_shared<const Errors>(std::move(errors))) {}
    std::shared_ptr<const Errors> errors;
    const void *details() const override { return errors.get(); }
};

// ---- The constraints ----------------------------------------------------------
// ok(value) is asked for values that aren't null, as null is valid for all
// constraints but @NotNull, @NotBlank and @NotEmpty (nulls = false).

struct Constraint {
    static constexpr bool nulls = true;
};

template <class T, class = void>
struct has_items : std::false_type {};
template <class T>
struct has_items<T, std::void_t<decltype(std::declval<const T &>().coil_items())>> : std::true_type {};
template <class T, class = void>
struct has_entries : std::false_type {};
template <class T>
struct has_entries<T, std::void_t<decltype(std::declval<const T &>().coil_entries())>> : std::true_type {};

inline Int size_of(const String &s) { return lang::StringOps::length(s).unchecked(); }
template <class T>
Int size_of(const T &v) {
    if constexpr (has_entries<T>::value) return Int(v.coil_entries().size());
    else return Int(v.coil_items().size());
}

struct NotNull : Constraint {
    static constexpr bool nulls = false;
    template <class T>
    bool ok(const T &) const { return true; }
};
struct Null : Constraint {
    template <class T>
    bool ok(const T &) const { return false; }
};
struct NotBlank : Constraint {
    static constexpr bool nulls = false;
    bool ok(const String &s) const { return !lang::StringOps::isBlank(s).unchecked(); }
};
struct NotEmpty : Constraint {
    static constexpr bool nulls = false;
    template <class T>
    bool ok(const T &v) const { return size_of(v) > 0; }
};
struct Size : Constraint {
    Int min, max;
    Size(Int lo, Int hi) : min(lo), max(hi) {}
    template <class T>
    bool ok(const T &v) const {
        Int n = size_of(v);
        return n >= min && n <= max;
    }
};
// @Min, @Max; @Positive and the like. NaN is never in range.
struct Min : Constraint {
    Int limit;
    explicit Min(Int l) : limit(l) {}
    bool ok(Int v) const { return v >= limit; }
    bool ok(Double v) const { return v >= static_cast<Double>(limit); }
    bool ok(Float v) const { return ok(Double(v)); }
};
struct Max : Constraint {
    Int limit;
    explicit Max(Int l) : limit(l) {}
    bool ok(Int v) const { return v <= limit; }
    bool ok(Double v) const { return v <= static_cast<Double>(limit); }
    bool ok(Float v) const { return ok(Double(v)); }
};
struct DecimalMin : Constraint {
    Double limit;
    bool inclusive;
    DecimalMin(Double l, bool i) : limit(l), inclusive(i) {}
    template <class T>
    bool ok(T v) const { return inclusive ? static_cast<Double>(v) >= limit : static_cast<Double>(v) > limit; }
};
struct DecimalMax : Constraint {
    Double limit;
    bool inclusive;
    DecimalMax(Double l, bool i) : limit(l), inclusive(i) {}
    template <class T>
    bool ok(T v) const { return inclusive ? static_cast<Double>(v) <= limit : static_cast<Double>(v) < limit; }
};
struct Digits : Constraint {
    Int integer, fraction;
    Digits(Int i, Int f) : integer(i), fraction(f) {}
    template <class T>
    bool ok(T v) const {
        char buf[400];
        std::to_chars_result r{buf, {}};
        if constexpr (std::is_same_v<T, Int>) r = std::to_chars(buf, buf + sizeof buf, v);
        else r = std::to_chars(buf, buf + sizeof buf, v, std::chars_format::fixed);
        String s(buf, r.ptr);
        if (s.find_first_of("in") != String::npos) return false; // inf, nan
        if (!s.empty() && s[0] == '-') s.erase(0, 1);
        std::size_t dot = s.find('.');
        Int whole = Int(dot == String::npos ? s.size() : dot), part = dot == String::npos ? 0 : Int(s.size() - dot - 1);
        return (s[0] == '0' ? 0 : whole) <= integer && part <= fraction;
    }
};
struct Pattern : Constraint {
    const coil_regex *re;
    explicit Pattern(const coil_regex &r) : re(&r) {}
    bool ok(const String &s) const {
        bool memory;
        bool matches = coil_regex_matches(re, s.data(), s.size(), &memory);
        if (!memory) throw std::bad_alloc();
        return matches;
    }
};
// A pattern of the program, compiled once. The compiler checked it.
struct Regex {
    coil_regex re;
    explicit Regex(const char *pattern) {
        char why[256];
        if (!coil_regex_compile(pattern, &re, why, sizeof why)) {
            throw Panic(String("IllegalArgumentException: Invalid regular expression: ") + why);
        }
    }
    ~Regex() { coil_regex_free(&re); }
    Regex(const Regex &) = delete;
    Regex &operator=(const Regex &) = delete;
};
// Hibernate Validator's: a@b is an address, and so is an empty text.
struct Email : Constraint {
    bool ok(const String &s) const {
        if (s.empty()) return true;
        std::size_t at = s.rfind('@');
        if (at == String::npos || at == 0 || at > 64 || s.size() - at - 1 > 255) return false;
        return local(s.substr(0, at)) && domain(s.substr(at + 1));
    }

private:
    static bool alnum(char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (static_cast<unsigned char>(c) >= 0x80);
    }
    static bool local(const String &s) {
        if (s.size() >= 2 && s[0] == '"' && s.back() == '"') {
            for (std::size_t i = 1; i + 1 < s.size(); i++) {
                if (s[i] == '\\' && i + 2 < s.size()) i++;
                else if (s[i] == '"' || s[i] == '\\' || s[i] == '\r' || s[i] == '\n') return false;
            }
            return true;
        }
        bool dot = true; // at the start, or after a dot
        for (char c : s) {
            if (c == '.') {
                if (dot) return false;
                dot = true;
            } else if (alnum(c) || std::strchr("!#$%&'*+/=?^_`{|}~-", c)) {
                dot = false;
            } else {
                return false;
            }
        }
        return !dot;
    }
    static bool domain(const String &s) {
        if (s.size() > 2 && s[0] == '[' && s.back() == ']') { // an IP address
            for (std::size_t i = 1; i + 1 < s.size(); i++) {
                if (!std::strchr("0123456789abcdefABCDEF.:IPv", s[i])) return false;
            }
            return true;
        }
        std::size_t label = 0;
        for (std::size_t i = 0; i <= s.size(); i++) {
            if (i < s.size() && s[i] != '.') {
                if (!alnum(s[i]) && s[i] != '-') return false;
                label++;
                continue;
            }
            if (label == 0 || label > 63 || s[i - label] == '-' || s[i - 1] == '-') return false;
            label = 0;
        }
        return true;
    }
};
// @Past, @PastOrPresent, @Future, @FutureOrPresent
struct When : Constraint {
    bool past, present;
    When(bool p, bool now) : past(p), present(now) {}
    template <class T>
    bool ok(const T &v) const {
        Nullable<T> now = T::now(), value = v;
        bool before = value.get("value").isBefore(now).unchecked(), after = now.get("now").isBefore(value).unchecked();
        return past ? before || (present && !after) : after || (present && !before);
    }
};
struct Asserts : Constraint {
    Boolean want;
    explicit Asserts(Boolean w) : want(w) {}
    bool ok(Boolean v) const { return v == want; }
};

// ---- Checking an object ---------------------------------------------------------

class Walk;

template <class T, class = void>
struct has_validate : std::false_type {};
template <class T>
struct has_validate<T, std::void_t<decltype(std::declval<T &>().coil_validate(std::declval<Walk &>()))>> : std::true_type {};

class Walk {
public:
    explicit Walk(String object) : object_(std::move(object)) {}

    template <class T, class C>
    void check(const char *name, const Nullable<T> &v, const C &constraint, const char *code, const char *message) {
        if (v.is_null() ? C::nulls : constraint.ok(v.unchecked())) return;
        errors.emplace_back(object_, path_.empty() ? String(name) : path_ + "." + name,
                            v.is_null() ? Nullable<Any>() : Nullable<Any>(Any(rt::view(v.unchecked()))), code, message);
    }

    // @Valid: what the value itself has to say.
    template <class T>
    void cascade(const char *name, const Nullable<T> &v) {
        std::size_t before = path_.size();
        if (*name) path_ += (path_.empty() ? "" : ".") + String(name);
        into(v);
        path_.resize(before);
    }
    // Every object, starting at the root.
    template <class T>
    void into(const Nullable<T> &v) {
        if (v.is_null()) return;
        const T &value = v.unchecked();
        if constexpr (has_entries<T>::value) {
            for (const auto &e : value.coil_entries()) item("[" + rt::str(e.coil_key()) + "]", e.coil_value());
        } else if constexpr (has_items<T>::value) {
            std::size_t i = 0;
            for (const auto &e : value.coil_items()) item("[" + std::to_string(i++) + "]", e);
        } else if constexpr (std::is_base_of_v<Poly, T>) {
            const_cast<Poly &>(static_cast<const Poly &>(value)).coil_validate_any(*this);
        } else if constexpr (has_validate<T>::value) {
            const_cast<T &>(value).coil_validate(*this);
        }
    }

    Errors errors;

private:
    template <class T>
    void item(const String &index, const Nullable<T> &v) {
        std::size_t before = path_.size();
        path_ += index;
        into(v);
        path_.resize(before);
    }

    String object_;
    String path_;
};

// Throws if a @Validated method's arguments, or an entity to save, aren't valid.
inline void require_valid(Walk &w) {
    if (w.errors.empty()) return;
    String m;
    for (FieldError &e : w.errors) {
        m += (m.empty() ? "" : ", ") + e.getField().unchecked() + ": " + e.getDefaultMessage().unchecked();
    }
    throw Violated(m, std::move(w.errors));
}

template <class T>
void check_entity(const Nullable<T> &e) {
    if constexpr (std::is_base_of_v<Poly, T> || has_validate<T>::value) {
        Walk w("");
        w.into(e);
        require_valid(w);
    }
}

} // namespace validation
} // namespace coil
