// java.lang.Class for Coil: the value of `X.class`, a Class<X>.
// Included at the end of <coil/runtime.hpp>.
//
// A Class is a handle: every Class<X> denotes the one class X, so == and
// equals() are true for any two of them. The generated class X provides
// coil_qualified ("boot.BootApp") and coil_simple ("BootApp").
#pragma once

#include <coil/runtime.hpp>

namespace coil {
namespace lang {

template <class T>
class Class : public Object {
public:
    static constexpr bool coil_handle = true;

    Nullable<String> getName() { return String(T::coil_qualified); }
    Nullable<String> getSimpleName() { return String(T::coil_simple); }

    String coil_str() const { return String("class ") + T::coil_qualified; }
    bool coil_eq(const Class &) const { return true; }
    Int coil_hash() const { return rt::jhash(String(T::coil_qualified)); }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<Class> &o) { return !o.is_null(); }
};

} // namespace lang
} // namespace coil
