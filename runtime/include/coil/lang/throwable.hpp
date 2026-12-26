// throw and catch. Coil's exception classes (Throwable, ...) are generated
// code (compiler/src/prelude.c); this is what connects them to C++ exceptions.
//
// Everything Coil code throws travels as a Thrown, which holds the object or
// builtin value. It is a Panic, so the runtime handles it like its own errors
// (exit code 1 from main, 500 from a web handler). The other way round, a
// runtime error caught by Coil code becomes an object of its exception class.
#pragma once

#include <coil/runtime.hpp>

#include <new>

namespace coil {
namespace rt {

// Creates the exception object for a runtime error: the class by its simple
// name, with a message. Set by programs that use exceptions.
using MakeThrowable = Any (*)(const String &name, const Nullable<String> &message);
inline MakeThrowable &make_throwable() {
    static MakeThrowable f = nullptr;
    return f;
}
inline bool set_make_throwable(MakeThrowable f) {
    make_throwable() = f;
    return true;
}

class Thrown : public Panic {
public:
    explicit Thrown(Any value) : Panic(String()), state_(std::make_shared<State>(std::move(value))) {}

    const std::shared_ptr<const Any> value() const { return {state_, &state_->value}; }

    // toString() is the program's code: called when the text is first needed.
    const char *what() const noexcept override {
        try {
            if (!state_->described) {
                state_->text = describe(false);
                state_->described = true;
            }
            return state_->text.c_str();
        } catch (...) {
            return state_->value.class_name(); // its toString() threw
        }
    }
    String trace() const override {
        try {
            return describe(true);
        } catch (...) {
            return state_->value.class_name();
        }
    }

private:
    struct State {
        explicit State(Any v) : value(std::move(v)) {}
        Any value;
        String text;
        bool described = false;
    };
    String describe(bool causes) const {
        ObjView v = state_->value.view();
        const Poly *p = v.ops->poly(v.p);
        if (p) return causes ? const_cast<Poly *>(p)->coil_trace() : const_cast<Poly *>(p)->coil_str();
        return String(v.ops->name(v.p)) + ": " + v.ops->str(v.p); // a builtin value: "Int: 5"
    }
    std::shared_ptr<State> state_;
};

// throw x; throwing null throws a NullPointerException, as in Java.
template <class X>
Thrown thrown(const X &x, const char *what) {
    ObjView v = view(x);
    if (v.is_null()) throw Panic(String("NullPointerException: Cannot throw \"") + what + "\" because it is null");
    return Thrown(Any(v));
}

// The exception being handled, as a Coil value. Created inside catch (...).
// Lends an error's details() to the constructor of its exception object.
inline const void *&pending_details() {
    thread_local const void *p = nullptr;
    return p;
}
struct details_scope {
    const void *before = pending_details();
    explicit details_scope(const void *p) { pending_details() = p; }
    ~details_scope() { pending_details() = before; }
    details_scope(const details_scope &) = delete;
    details_scope &operator=(const details_scope &) = delete;
};

class Caught {
public:
    Caught() {
        try {
            throw;
        } catch (const Thrown &t) {
            value_ = t.value();
        } catch (const std::bad_alloc &) {
            make("OutOfMemoryError", null);
        } catch (const std::exception &e) {
            // "Type: message", or only "Type"
            const auto *panic = dynamic_cast<const Panic *>(&e);
            details_scope scope(panic ? panic->details() : nullptr);
            String text = e.what();
            std::size_t colon = text.find(": ");
            String name = text.substr(0, colon);
            if (colon == String::npos) make(name, null);
            else make(name, text.substr(colon + 2));
        } catch (...) {
            make("InternalError", String("unknown C++ exception"));
        }
    }

    explicit Caught(std::shared_ptr<const Any> value) : value_(std::move(value)) {}

    // An exception object, or null for a builtin value.
    Poly *object() const {
        ObjView v = value_->view();
        return const_cast<Poly *>(v.ops->poly(v.p));
    }

    template <class T>
    bool is() const {
        if constexpr (std::is_same_v<T, Any>) return true;
        else return value_->view().template as<T>() != nullptr;
    }
    template <class T>
    Nullable<T> get() const {
        if constexpr (std::is_same_v<T, Any>) return Nullable<Any>(*value_);
        else return Nullable<T>(*value_->view().template as<T>());
    }

private:
    void make(const String &name, const Nullable<String> &message) {
        value_ = std::make_shared<const Any>(make_throwable()(name, message));
    }
    std::shared_ptr<const Any> value_;
};

inline void print_trace(const String &text) {
    std::fflush(stdout);
    std::fprintf(stderr, "%s\n", text.c_str());
}

} // namespace rt
} // namespace coil
