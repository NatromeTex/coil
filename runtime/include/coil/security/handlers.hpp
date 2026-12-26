// What a program can answer itself in the security filter chain: entry
// points, access denied handlers, and what follows a login or a logout. Part
// of <coil/security/web.hpp>.
//
// Their methods take coil.lang's exception classes, which are the program's
// code: only declared here, and complete before anything below that uses them
// is instantiated. The runtime reaches the methods through the functions that
// set_handler_calls() makes, which the generated code calls.
#pragma once

#include <coil/security/web.hpp>

namespace coil_user {
namespace coil {
namespace lang {
class AuthenticationException;
class AccessDeniedException;
} // namespace lang
} // namespace coil
} // namespace coil_user

namespace coil {

template <>
struct is_poly<::coil_user::coil::lang::AuthenticationException> : std::true_type {};
template <>
struct is_poly<::coil_user::coil::lang::AccessDeniedException> : std::true_type {};

namespace security {

namespace detail {
using AuthenticationError = ::coil_user::coil::lang::AuthenticationException;
using AccessError = ::coil_user::coil::lang::AccessDeniedException;
using Req = Nullable<http::Request>;
using Resp = Nullable<http::Response>;
} // namespace detail

#define COIL_HANDLER(NAME, METHOD, ARG)                                                         \
    class NAME : public virtual Poly {                                                          \
    public:                                                                                     \
        virtual void METHOD(detail::Req request, detail::Resp response, Nullable<ARG> about) = 0; \
        NAME *coil_clone() const override = 0;                                                  \
    };                                                                                          \
    template <class L, class A = ARG>                                                           \
    class NAME##_coil_fn final : public rt::LambdaBase<NAME> {                                  \
    public:                                                                                     \
        NAME##_coil_fn(const char *owner, L f) : rt::LambdaBase<NAME>(owner), f_(std::move(f)) {} \
        void METHOD(detail::Req q, detail::Resp r, Nullable<A> a) override { f_(q, r, a); }     \
        NAME##_coil_fn *coil_clone() const override { return new NAME##_coil_fn(*this); }       \
                                                                                                \
    private:                                                                                    \
        L f_;                                                                                   \
    };                                                                                          \
    template <class L>                                                                          \
    NAME##_coil_fn<L> NAME##_coil_lambda(const char *owner, L f) {                              \
        return NAME##_coil_fn<L>(owner, std::move(f));                                          \
    }

COIL_HANDLER(AuthenticationEntryPoint, commence, detail::AuthenticationError)
COIL_HANDLER(AccessDeniedHandler, handle, detail::AccessError)
COIL_HANDLER(AuthenticationSuccessHandler, onAuthenticationSuccess, Authentication)
COIL_HANDLER(AuthenticationFailureHandler, onAuthenticationFailure, detail::AuthenticationError)
COIL_HANDLER(LogoutSuccessHandler, onLogoutSuccess, Authentication)
COIL_HANDLER(LogoutHandler, logout, Authentication)
#undef COIL_HANDLER

} // namespace security

template <>
struct is_poly<security::AuthenticationEntryPoint> : std::true_type {};
template <>
struct is_poly<security::AccessDeniedHandler> : std::true_type {};
template <>
struct is_poly<security::AuthenticationSuccessHandler> : std::true_type {};
template <>
struct is_poly<security::AuthenticationFailureHandler> : std::true_type {};
template <>
struct is_poly<security::LogoutSuccessHandler> : std::true_type {};
template <>
struct is_poly<security::LogoutHandler> : std::true_type {};

namespace security {

namespace detail {

struct HandlerCalls {
    void (*commence)(AuthenticationEntryPoint &, Req, Resp, const std::exception_ptr &) = nullptr;
    void (*denied)(AccessDeniedHandler &, Req, Resp, const std::exception_ptr &) = nullptr;
    void (*failed)(AuthenticationFailureHandler &, Req, Resp, const std::exception_ptr &) = nullptr;
};
inline HandlerCalls &handler_calls() {
    static HandlerCalls c;
    return c;
}

// The exception as the program's class E: what the runtime threw becomes an
// object of the nearest class that the program has.
template <class E>
Nullable<E> as_object(const std::exception_ptr &p) {
    try {
        std::rethrow_exception(p);
    } catch (...) {
        rt::Caught c;
        return c.template is<E>() ? c.template get<E>() : Nullable<E>();
    }
}

template <class A, class D>
bool set_handler_calls() {
    HandlerCalls &c = handler_calls();
    c.commence = [](AuthenticationEntryPoint &h, Req q, Resp r, const std::exception_ptr &e) {
        h.commence(q, r, as_object<A>(e));
    };
    c.denied = [](AccessDeniedHandler &h, Req q, Resp r, const std::exception_ptr &e) { h.handle(q, r, as_object<D>(e)); };
    c.failed = [](AuthenticationFailureHandler &h, Req q, Resp r, const std::exception_ptr &e) {
        h.onAuthenticationFailure(q, r, as_object<A>(e));
    };
    return true;
}

} // namespace detail

// ---- Spring's ready-made ones --------------------------------------------------------

template <class E = detail::AuthenticationError>
class HttpStatusEntryPointOf : public detail::LibObject<AuthenticationEntryPoint, HttpStatusEntryPointOf<E>> {
public:
    static constexpr const char *coil_name = "coil.security.HttpStatusEntryPoint";
    HttpStatusEntryPointOf() = default;
    explicit HttpStatusEntryPointOf(const Nullable<Int> &status) : status_(rt::need(status, "httpStatus cannot be null")) {}
    void commence(detail::Req, detail::Resp response, Nullable<E>) override { response.get("response").setStatus(status_); }

private:
    Int status_ = 401;
};
using HttpStatusEntryPoint = HttpStatusEntryPointOf<>;

template <class E = detail::AuthenticationError>
class LoginUrlAuthenticationEntryPointOf
    : public detail::LibObject<AuthenticationEntryPoint, LoginUrlAuthenticationEntryPointOf<E>> {
public:
    static constexpr const char *coil_name = "coil.security.LoginUrlAuthenticationEntryPoint";
    LoginUrlAuthenticationEntryPointOf() = default;
    explicit LoginUrlAuthenticationEntryPointOf(const Nullable<String> &url)
        : url_(rt::need(url, "loginFormUrl cannot be null")) {}
    void commence(detail::Req, detail::Resp response, Nullable<E>) override { response.get("response").sendRedirect(url_); }

private:
    String url_ = "/login";
};
using LoginUrlAuthenticationEntryPoint = LoginUrlAuthenticationEntryPointOf<>;

class HttpStatusReturningLogoutSuccessHandler
    : public detail::LibObject<LogoutSuccessHandler, HttpStatusReturningLogoutSuccessHandler> {
public:
    static constexpr const char *coil_name = "coil.security.HttpStatusReturningLogoutSuccessHandler";
    HttpStatusReturningLogoutSuccessHandler() = default;
    explicit HttpStatusReturningLogoutSuccessHandler(const Nullable<Int> &status)
        : status_(rt::need(status, "The provided HttpStatus must not be null.")) {}
    void onLogoutSuccess(detail::Req, detail::Resp response, Nullable<Authentication>) override {
        response.get("response").setStatus(status_);
    }

private:
    Int status_ = 200;
};

} // namespace security
} // namespace coil
