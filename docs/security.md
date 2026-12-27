# Web security

`coil.security` guards an application's requests the way Spring Security does: logins with a
form, HTTP Basic or a JWT, rules for who may call which URL, CSRF protection, sessions, and
checks on methods. The classes, annotations and messages are Spring Security's, so most
configurations carry over with only the imports changed.

Passwords, hashes, encryption and JWTs on their own are in the
[standard library](standard-library.md#security).

## Turning it on

An application is secured when it has any of these:

- a `SecurityFilterChain` bean
- a `UserDetailsService`, `AuthenticationProvider` or `AuthenticationManager` bean
- a class with `@EnableWebSecurity`
- settings under `coil.security.oauth2`

In Spring Boot, adding the starter is enough. Coil has no class path, so add
`@EnableWebSecurity` to get the same defaults:

```java
// src/shop/ShopApp.cl
entry shop.ShopApp;

import coil.boot.Application;
import coil.boot.CoilApplication;
import coil.security.EnableWebSecurity;
import coil.security.Principal;
import coil.web.RestController;
import coil.web.httpMethod.Get;

@Application
@EnableWebSecurity
@RestController
public class ShopApp {
    @Get("/hello")
    String hello(Principal user) {
        return "hello " + user.getName();
    }

    static void main() {
        CoilApplication.run(ShopApp.class);
    }
}
```

Then, as in Spring Boot:

- Every request needs a login, by form or by HTTP Basic.
- There is one user, `user`, whose password is logged at startup:

  ```
  WARN coil.security.UserDetailsServiceAutoConfiguration :

  Using generated security password: 3b2c8e4d-...
  ```

- Set the user in `application.toml` instead:

  ```toml
  [coil.security.user]
  name = "admin"
  password = "s3cret"
  roles = "ADMIN, OPS"
  ```

The generated user exists only when the application has no `UserDetailsService`,
`AuthenticationProvider`, `AuthenticationManager`, `JwtDecoder` or `ClientRegistrationRepository`
bean, and no settings for them.

## The filter chain

A `@Bean` method that takes an `HttpSecurity` and returns its `build()` configures the chain:

```java
// src/shop/SecurityConfig.cl
module shop;

import coil.boot.Bean;
import coil.boot.Configuration;
import coil.http.HttpMethod;
import coil.security.BCryptPasswordEncoder;
import coil.security.Customizer;
import coil.security.EnableMethodSecurity;
import coil.security.HttpSecurity;
import coil.security.InMemoryUserDetailsManager;
import coil.security.PasswordEncoder;
import coil.security.SecurityFilterChain;
import coil.security.User;
import coil.security.UserDetails;
import coil.security.UserDetailsService;

@Configuration
@EnableMethodSecurity(securedEnabled = true)
public class SecurityConfig {
    @Bean
    public SecurityFilterChain filterChain(HttpSecurity http) throws Exception {
        http.authorizeHttpRequests(auth -> auth
                .requestMatchers("/public/**").permitAll()
                .requestMatchers(HttpMethod.DELETE, "/books/**").hasRole("ADMIN")
                .requestMatchers("/admin/**").hasRole("ADMIN")
                .anyRequest().authenticated())
            .httpBasic(Customizer.withDefaults())
            .formLogin(Customizer.withDefaults())
            .csrf(csrf -> csrf.ignoringRequestMatchers("/api/**"));
        return http.build();
    }

    @Bean
    public UserDetailsService users(PasswordEncoder encoder) {
        UserDetails ann = User.withUsername("ann").password(encoder.encode("secret")).roles("USER").build();
        UserDetails bob = User.withUsername("bob").password(encoder.encode("admin")).roles("USER", "ADMIN").build();
        return new InMemoryUserDetailsManager(ann, bob);
    }

    @Bean
    public PasswordEncoder passwordEncoder() {
        return new BCryptPasswordEncoder();
    }
}
```

Each `@Bean` method that asks for an `HttpSecurity` gets a new one. Several chains can have a
`securityMatcher("/api/**")` each: a request goes to the first chain that matches it.

| `HttpSecurity` method | Configures |
| --- | --- |
| `authorizeHttpRequests(...)` | [Who may call which URL](#access-rules) |
| `formLogin(...)` | [The login form](#form-login) |
| `httpBasic(...)` | HTTP Basic: `realmName(name)` |
| `oauth2ResourceServer(o -> o.jwt(...))` | [Bearer JWTs](#jwts) |
| `oauth2Login(...)` | [Logins with Google, GitHub and others](#oauth2-login) |
| `rememberMe(...)` | [Logins that outlive the session](#remember-me) |
| `exceptionHandling(...)` | [Your own answers](#your-own-answers): `authenticationEntryPoint`, `accessDeniedHandler`, `accessDeniedPage` |
| `logout(...)` | `logoutUrl`, `logoutSuccessUrl`, `logoutSuccessHandler`, `addLogoutHandler`, `invalidateHttpSession`, `clearAuthentication`, `deleteCookies`, `permitAll` |
| `csrf(...)` | [CSRF](#csrf) |
| `sessionManagement(...)` | `sessionCreationPolicy(SessionCreationPolicy.STATELESS)`, `ALWAYS`, `NEVER` or `IF_REQUIRED` |
| `headers(...)` | `frameOptions(f -> f.sameOrigin())`, `deny()` or `disable()`; `cacheControl(c -> c.disable())` |
| `anonymous(...)` | `disable()`: no anonymous user, so `Authentication` is `null` |
| `securityMatcher(patterns...)` | Which requests this chain handles |
| `userDetailsService(...)`, `authenticationProvider(...)`, `authenticationManager(...)` | How this chain checks passwords |
| `addFilterBefore(filter, X.class)`, `addFilterAfter`, `addFilterAt` | [Your own filter](#filters) in the chain |

Every configurer has `disable()`, and `AbstractHttpConfigurer::disable` works as the
customizer: `.csrf(AbstractHttpConfigurer::disable)`.

Without a `SecurityFilterChain` bean, the chain is Spring Boot's default:
`anyRequest().authenticated()`, with a login form and HTTP Basic.

### Access rules

Rules are checked in order and the first one that matches decides. A request that no rule
matches is refused, so end with `anyRequest()`.

| Matcher | Matches |
| --- | --- |
| `requestMatchers("/books", "/books/*")` | These paths, by any method |
| `requestMatchers(HttpMethod.POST, "/books/**")` | These paths, by this method |
| `requestMatchers(HttpMethod.GET)` | Any path, by this method |
| `anyRequest()` | Everything else. It must come last |

In a pattern, `*` and `?` match within a segment, `**` matches any number of segments, and
`{name}` matches one or more characters of a segment, as in `/poster/{id}.avif`. Patterns are
matched against the decoded path, as routes are.

Rules also protect the files of [static folders](web.md#static-folders), which are matched the
same way and only by their exact names.

In patterns, `*` matches within one path segment, `**` any number of segments (`/api/**` also
matches `/api`), `?` one character, and `{id}` one segment.

| Rule | Allows |
| --- | --- |
| `permitAll()` | Everyone, logged in or not |
| `denyAll()` | No one |
| `authenticated()` | Users who logged in |
| `fullyAuthenticated()` | Those who did so in this session, and weren't [remembered](#remember-me) |
| `rememberMe()` | Only those who were remembered |
| `anonymous()` | Only users who didn't |
| `hasRole("ADMIN")`, `hasAnyRole("A", "B")` | Users with `ROLE_ADMIN`, ... |
| `hasAuthority("SCOPE_read")`, `hasAnyAuthority(...)` | Users with exactly this authority |

### What the client gets

| Case | Answer |
| --- | --- |
| Not logged in, the browser asks for HTML, form login is on | `302` to `/login`; after the login, back to the page |
| Not logged in, HTTP Basic is on | `401` with `WWW-Authenticate: Basic realm="Realm"` |
| Not logged in, bearer JWTs are on | `401` with `WWW-Authenticate: Bearer` |
| Wrong password with HTTP Basic | `401` |
| Logged in, but a rule or a method check refuses | `403` with the usual [error body](web.md#errors) |
| Missing or wrong CSRF token | `403` |

These answers have an error body only for users who logged in, as in Spring Boot; the others
get an empty body.

Every answer of the chain carries Spring Security's headers: `X-Content-Type-Options: nosniff`,
`X-XSS-Protection: 0`, `Cache-Control: no-cache, no-store, max-age=0, must-revalidate`,
`Pragma: no-cache`, `Expires: 0` and `X-Frame-Options: DENY`.

### Your own answers

An `AuthenticationEntryPoint` answers those who aren't logged in, and an `AccessDeniedHandler` those
who aren't allowed. Each has one method, so a lambda can be one:

```java
http.exceptionHandling(e -> e
    .authenticationEntryPoint((request, response, problem) -> {
        response.setStatus(401);
        response.setContentType("application/json");
        response.getWriter().write("{\"error\":\"log in first\"}");
    })
    .accessDeniedHandler((request, response, problem) -> response.sendError(404)));
```

- `new HttpStatusEntryPoint(401)` answers with only a status.
- `httpBasic(b -> b.authenticationEntryPoint(...))` answers wrong passwords.
- `formLogin` and `oauth2Login` have `successHandler((request, response, authentication) -> ...)` and
  `failureHandler((request, response, exception) -> ...)`, which replace the redirects after a login.
- `logout` has `logoutSuccessHandler`, for example `new HttpStatusReturningLogoutSuccessHandler(204)`,
  and `addLogoutHandler`, which runs before it.

## Users

`UserDetailsService` finds a user by name. `InMemoryUserDetailsManager` keeps users in memory,
or write your own:

```java
// src/shop/AccountUsers.cl
module shop;

import coil.boot.Service;
import coil.security.User;
import coil.security.UserDetails;
import coil.security.UserDetailsService;

@Service
public class AccountUsers implements UserDetailsService {
    public UserDetails loadUserByUsername(String username) {
        if (!username.equals("ann")) throw new UsernameNotFoundException(username);
        return User.withUsername("ann").password("{noop}secret").roles("USER").build();
    }
}
```

- `User.withUsername(name)` and `User.builder()` return a `User.UserBuilder` with `password`,
  `roles` (which adds `ROLE_`), `authorities`, `accountLocked`, `disabled`, `accountExpired`,
  `credentialsExpired` and `build()`.
- Passwords are checked with the `PasswordEncoder` bean, or else with
  `PasswordEncoderFactories.createDelegatingPasswordEncoder()`, which reads the `{bcrypt}`,
  `{noop}`, ... prefix of the stored password.
- A locked, disabled or expired account can't log in, with Spring Security's messages.

To check a password yourself, such as in a login endpoint that returns a JWT, take the
application's `AuthenticationManager` from `AuthenticationConfiguration`:

```java
@Bean
public AuthenticationManager authenticationManager(AuthenticationConfiguration config) {
    return config.getAuthenticationManager();
}
```

and call `manager.authenticate(UsernamePasswordAuthenticationToken.unauthenticated(name, password))`.
It throws `BadCredentialsException` for a wrong password.

## Who is calling

A handler method can ask for the user:

| Parameter | Receives |
| --- | --- |
| `Authentication auth` or `Principal user` | The user who logged in, or `null` |
| `@AuthenticationPrincipal UserDetails user` | Its principal: the `UserDetails`, or with JWTs the `Jwt`. `null` if it is of another type |
| `CsrfToken token` | The [CSRF token](#csrf) |

Anywhere else, `SecurityContextHolder.getContext().getAuthentication()` returns it. Each request
thread has its own.

`Authentication` has `getName()`, `getAuthorities()`, `getPrincipal()`, `getCredentials()`,
`getDetails()` and `isAuthenticated()`.

## Form login

`formLogin(Customizer.withDefaults())` serves a login page at `GET /login` and checks it at
`POST /login`, with the parameters `username` and `password`. After a login the user goes
back to the page that asked for it, else to `/`. A failed one goes to `/login?error`.
`GET /logout` asks to confirm, and `POST /logout` logs out and goes to `/login?logout`.

| `FormLoginConfigurer` method | |
| --- | --- |
| `loginPage("/signin")` | Your own page: Coil no longer serves one. Add `permitAll()` |
| `loginProcessingUrl(url)` | Where the form posts to |
| `defaultSuccessUrl(url)`, `defaultSuccessUrl(url, true)` | Where to go after a login; `true`: always |
| `failureUrl(url)` | Where to go after a failure |
| `usernameParameter(name)`, `passwordParameter(name)` | The form's field names |
| `permitAll()` | Let everyone reach the login URLs |

### Sessions

A login is kept in a session, named by the `JSESSIONID` cookie, for
`server.servlet.session.timeout` (`30m` by default) after the last request. The session gets
a new id when the user logs in. Sessions are kept in memory, so they end when the program does.

With `SessionCreationPolicy.STATELESS` there are no sessions: each request has to log in, as
with JWTs.

### Remember-me

`rememberMe(r -> r.key("a long secret"))` adds a checkbox to the login page. Whoever ticks it gets a
`remember-me` cookie, and is logged in by it when the session has ended.

| `RememberMeConfigurer` method | |
| --- | --- |
| `key(secret)` | Signs the cookies. Without one it is random, so cookies end when the program does |
| `tokenValiditySeconds(n)` | How long a cookie lasts: two weeks by default |
| `alwaysRemember(true)` | Without asking |
| `rememberMeParameter(name)` | The form's field, `remember-me` by default |
| `rememberMeCookieName(name)`, `rememberMeCookieDomain(domain)`, `useSecureCookie(true)` | The cookie |
| `userDetailsService(users)` | Where to look up the user, if not the bean |

Changing the password makes a user's cookies invalid, and logging out deletes the cookie. Ask for
`fullyAuthenticated()` where a remembered user should enter the password again.

## OAuth2 login

Users can log in with an account they have elsewhere. Register your application there, with
`https://your-server/login/oauth2/code/google` as its redirect URL, and put what you get into
`application.toml`:

```toml
[coil.security.oauth2.client.registration.google]
client-id = "..."
client-secret = "${env.GOOGLE_SECRET}"

[coil.security.oauth2.client.registration.github]
client-id = "..."
client-secret = "${env.GITHUB_SECRET}"
```

That is enough: every request then needs a login, and `/login` offers these providers. If there is
only one, it goes there at once. With a `SecurityFilterChain` of your own, add
`oauth2Login(Customizer.withDefaults())`.

`google` and `github` are known. For others, name the provider too. One with OpenID Connect needs
only its issuer:

```toml
[coil.security.oauth2.client.registration.work]
client-id = "shop"
client-secret = "${env.WORK_SECRET}"
client-name = "Work account"
scope = ["openid", "email"]
provider = "corp"

[coil.security.oauth2.client.provider.corp]
issuer-uri = "https://sso.example.com/realms/main"
```

Without an issuer, set `authorization-uri`, `token-uri`, `user-info-uri` and `user-name-attribute`.

A handler gets the user as `@AuthenticationPrincipal OAuth2User user`, or `OidcUser` with OpenID
Connect. `getAttribute("email")` has what the provider told, and `getName()` is their id there.
They have the authority `OAUTH2_USER` or `OIDC_USER`, and `SCOPE_...` for each scope. To give roles of
your own, replace the service that loads the user:

```java
http.oauth2Login(login -> login
    .defaultSuccessUrl("/home")
    .userInfoEndpoint(info -> info.userService(request -> {
        OAuth2User user = new DefaultOAuth2UserService().loadUser(request);
        return new DefaultOAuth2User(List.of(new SimpleGrantedAuthority("ROLE_ADMIN")), user.getAttributes(), "id");
    })));
```

- `info.oidcUserService(...)` does the same for OpenID Connect.
- `oauth2Login` also has `loginPage`, `failureUrl`, `successHandler`, `failureHandler`, `permitAll` and
  `clientRegistrationRepository`. That, or a `ClientRegistrationRepository` bean such as
  `InMemoryClientRegistrationRepository`, replaces the settings:
  `CommonOAuth2Provider.GOOGLE.getBuilder("google").clientId(...).clientSecret(...).build()`.
- Coil always uses PKCE, and checks `state`, and the `nonce` and signature of an ID token.
- Tokens are not refreshed, and only the authorization code grant is supported.

### HTTPS to other servers

Coil has its own TLS client for these requests, which no one outside the project has reviewed yet.
It speaks **only TLS 1.3**, with `TLS_AES_128_GCM_SHA256` and `secp256r1`, so it can't reach servers
that lack them. Certificates are checked against the system's: on Windows its certificate store, on
Linux and macOS the usual files. `SSL_CERT_FILE` names another file.

## CSRF

Requests other than `GET`, `HEAD`, `TRACE` and `OPTIONS` need a CSRF token, sent as the `_csrf`
form field or the `X-CSRF-TOKEN` header. The login page includes it. A handler gets it as a
`CsrfToken` parameter, with `getToken()`, `getParameterName()` and `getHeaderName()`.

A [file upload](web.md#file-uploads) is checked before its body is read, so send its token in
the header, or in the URL as `?_csrf=...` (which may end up in logs). A `_csrf` field inside a
multipart body isn't read, and the request is answered `403`. Spring behaves the same unless its
`MultipartFilter` is added.

- `csrf(c -> c.ignoringRequestMatchers("/api/**"))` turns it off for some paths.
- `csrf(AbstractHttpConfigurer::disable)` turns it off. Do that for APIs that only take
  bearer tokens; requests with a bearer token need no CSRF token anyway.
- `csrf(c -> c.csrfTokenRepository(CookieCsrfTokenRepository.withHttpOnlyFalse()))` keeps the
  token in an `XSRF-TOKEN` cookie, for JavaScript clients that send it back as `X-XSRF-TOKEN`.
  Unlike Spring, the cookie is set on the first response that lacks it.

## CORS

Browsers send a cross-origin preflight request without cookies or an `Authorization` header,
so a chain that needs a login would refuse it. `cors()` puts Spring's `CorsFilter` in the
chain, before CSRF and the logins. The filter answers preflight requests itself and adds the
CORS headers to the other responses. See [CORS](web.md#cors) for what the headers mean.

```java
import coil.util.List;
import coil.web.CorsConfiguration;
import coil.web.CorsConfigurationSource;
import coil.web.UrlBasedCorsConfigurationSource;

@Bean
public SecurityFilterChain filterChain(HttpSecurity http) throws Exception {
    http.cors(Customizer.withDefaults())
        .authorizeHttpRequests(auth -> auth.anyRequest().authenticated())
        .httpBasic(Customizer.withDefaults());
    return http.build();
}

@Bean
public CorsConfigurationSource corsConfigurationSource() {
    CorsConfiguration config = new CorsConfiguration();
    config.setAllowedOrigins(List.of("https://shop.example.com"));
    config.setAllowedMethods(List.of("GET", "POST"));
    config.addAllowedHeader("Authorization");
    config.setAllowCredentials(true);
    UrlBasedCorsConfigurationSource source = new UrlBasedCorsConfigurationSource();
    source.registerCorsConfiguration("/**", config);
    return source;
}
```

- The configuration comes from `cors(c -> c.configurationSource(source))`, else from the
  application's `CorsConfigurationSource` bean if it has exactly one, else from the
  `@CrossOrigin` annotations and `WebMvcConfigurer` mappings of the handlers.
- With exactly one `CorsConfigurationSource` bean, every chain gets `cors()` without asking, as
  in Spring Security. `cors(c -> c.disable())` turns it off.
- `CorsConfigurationSource` has one method, so a lambda can be one:
  `c.configurationSource(request -> config)`.
- A `CorsConfiguration` starts empty, which allows nothing. `applyPermitDefaultValues()` gives
  it the defaults of `@CrossOrigin`. `combine(other)` adds another configuration to it.

## WebSockets

The handshake of a [WebSocket](web.md#websockets) is an ordinary `GET` that goes through the
security chain and the filters. A rule such as `.requestMatchers("/chat").authenticated()`
refuses a client with `401` or `403` as it would any request, and `session.getPrincipal()` is
who logged in. Browsers send their session cookie and any saved HTTP Basic login with it.

- The security context isn't set in the handler's callbacks, so `SecurityContextHolder` and
  method security see no user there. Use `session.getPrincipal()`.
- CORS doesn't apply to WebSockets, so a page of any site can try to connect with your user's
  cookie. That is why the server checks the `Origin` header: by default only your own origin may
  connect. Don't allow `"*"` for a handler that relies on cookies. See
  [Registering handlers](web.md#registering-handlers).
- CSRF tokens aren't involved, and there is no session fixation to guard against.
- Access is checked once, at the handshake. A logout or an expired session doesn't close the
  WebSockets that are open.
- Behind a reverse proxy, pass the `Host` header on, or list the public origin with
  `setAllowedOrigins`.

## JWTs

A resource server takes `Authorization: Bearer <token>` and checks it with the `JwtDecoder`
bean:

```java
// src/api/ApiSecurity.cl
module api;

import coil.boot.Bean;
import coil.boot.Configuration;
import coil.security.AbstractHttpConfigurer;
import coil.security.Customizer;
import coil.security.HttpSecurity;
import coil.security.SecurityFilterChain;
import coil.security.SessionCreationPolicy;
import coil.security.jwt.JwtDecoder;
import coil.security.jwt.NimbusJwtDecoder;

@Configuration
public class ApiSecurity {
    @Bean
    public SecurityFilterChain api(HttpSecurity http) {
        return http
            .csrf(AbstractHttpConfigurer::disable)
            .sessionManagement(s -> s.sessionCreationPolicy(SessionCreationPolicy.STATELESS))
            .authorizeHttpRequests(auth -> auth
                .requestMatchers("/token").permitAll()
                .requestMatchers("/admin/**").hasAuthority("SCOPE_admin")
                .anyRequest().authenticated())
            .oauth2ResourceServer(o -> o.jwt(Customizer.withDefaults()))
            .build();
    }

    @Bean
    public JwtDecoder jwtDecoder() {
        return NimbusJwtDecoder.withSecretKey("0123456789abcdef0123456789abcdef").build();
    }
}
```

- The token's `sub` is the user's name, and its `scope` or `scp` claim gives authorities such
  as `SCOPE_admin`. To read roles from another claim, give `jwt(...)` a
  `jwtAuthenticationConverter` whose `JwtGrantedAuthoritiesConverter` has
  `setAuthoritiesClaimName("roles")` and `setAuthorityPrefix("ROLE_")`.
- An invalid or expired token answers `401` with `WWW-Authenticate: Bearer error="invalid_token", ...`,
  and a valid one without the authority a rule asks for answers `403` with
  `error="insufficient_scope"`.
- `jwt(j -> j.decoder(d))` uses a decoder that isn't a bean.

If another server makes the tokens, no bean is needed. Name it in `application.toml`:

```toml
[coil.security.oauth2.resourceserver.jwt]
issuer-uri = "https://sso.example.com/realms/main"
audiences = ["shop"]
```

Coil then gets its keys [over HTTPS](#https-to-other-servers) and checks the tokens' signature, times
and issuer, and the audience if you set `audiences`. `jwk-set-uri` names the address of the keys, if
the server has no OpenID Connect discovery. [More checks](standard-library.md#more-checks) are
possible with a decoder of your own.

## Method security

With `@EnableMethodSecurity` on a class, as on `SecurityConfig` [above](#the-filter-chain),
annotations on a component's methods check the caller before the method runs:

```java
// src/shop/Orders.cl
module shop;

import coil.boot.Service;
import coil.security.PreAuthorize;
import coil.security.Secured;

@Service
public class Orders {
    @PreAuthorize("#owner == authentication.name or hasRole('ADMIN')")
    public String ordersOf(String owner) {
        return "orders of " + owner;
    }

    @Secured("ROLE_ADMIN")
    public Int count() {
        return 42;
    }
}
```

| Annotation | Needs | Checks |
| --- | --- | --- |
| `@PreAuthorize("expression")` | `@EnableMethodSecurity` | The expression |
| `@PostAuthorize("expression")` | `@EnableMethodSecurity` | The expression, after the method ran, with its result as `returnObject` |
| `@Secured({"ROLE_A", "ROLE_B"})` | `@EnableMethodSecurity(securedEnabled = true)` | Any of these authorities |
| `@RolesAllowed({"A", "B"})` | `@EnableMethodSecurity(jsr250Enabled = true)` | Any of these roles |

On a class, they apply to its public methods. Without the setting they need, they are ignored
with a warning, as Spring ignores them.

A refusal throws `AuthorizationDeniedException`, which the chain answers with `403`, or a
login for users who haven't logged in. Without a logged-in or anonymous user (in a
`@Scheduled` method, say), it throws `AuthenticationCredentialsNotFoundException`.

Expressions have `hasRole`, `hasAnyRole`, `hasAuthority`, `hasAnyAuthority`,
`isAuthenticated()`, `isAnonymous()`, `isRememberMe()`, `isFullyAuthenticated()`, `permitAll`, `denyAll`,
`and`, `or`, `not` (also `&&`, `||`, `!`), `==` and `!=`, the method's parameters as `#name`,
`authentication.name`, `principal.username`, and text and number literals. Using a parameter
that doesn't exist is a compile error.

They can go into objects, by a field, getter or method without arguments:
`@PostAuthorize("returnObject == null or returnObject.owner == authentication.name")`, or
`#order.customer.getName()`. **`@PostAuthorize` can't undo what the method did**, unless that was in a
transaction that the exception ends.

## Filters

A class that implements `coil.http.Filter`, or extends `coil.web.OncePerRequestFilter`, can
look at every request:

```java
// src/shop/TraceFilter.cl
module shop;

import coil.http.FilterChain;
import coil.http.Request;
import coil.http.Response;
import coil.web.OncePerRequestFilter;

public class TraceFilter extends OncePerRequestFilter {
    @Override
    protected void doFilterInternal(Request request, Response response, FilterChain chain) {
        response.setHeader("X-Trace", request.getMethod() + " " + request.getRequestURI());
        chain.doFilter(request, response);
    }
}
```

- A filter that is a component (`@Component`) runs for every request, after the security
  chain.
- `http.addFilterBefore(new TraceFilter(), UsernamePasswordAuthenticationFilter.class)` puts
  it in the security chain instead. The places are Spring's: `SecurityContextHolderFilter`,
  `CorsFilter`, `CsrfFilter`, `LogoutFilter`, `OAuth2AuthorizationRequestRedirectFilter`,
  `OAuth2LoginAuthenticationFilter`, `UsernamePasswordAuthenticationFilter`,
  `BearerTokenAuthenticationFilter`, `BasicAuthenticationFilter`, `RememberMeAuthenticationFilter`,
  `AnonymousAuthenticationFilter`, `ExceptionTranslationFilter` and `AuthorizationFilter`.
- Not calling `chain.doFilter` ends the request with the response as the filter left it.
  `coil.http.Response` has `setStatus`, `setHeader`, `addHeader`, `setContentType`,
  `sendError(status)`, `sendRedirect(url)` and `getWriter()`.
- A `Response` parameter of a handler method is the same object.
- The security chain and the filters run before an [upload](web.md#file-uploads) or a body over
  64 KB is read. A filter that calls `request.getParameter` on a multipart request, or
  `request.getBody`, reads it there, within the upload limits. Put such a filter after the
  authorization, or anyone can make the server read a body.
- The login and the OAuth2 callback read parameters for clients that aren't logged in yet. For a
  multipart request they read at most `server.tomcat.max-http-form-post-size`, 2 MB.

## Differences from Spring Security

- Security is on only when the application [asks for it](#turning-it-on).
- `@PreAuthorize` and the others also check calls from within the same class, which Spring's
  proxies don't see.
- Exceptions of Spring Security, such as `BadCredentialsException`, need no import, like the
  other [exception classes](language.md#the-exception-classes).
- Not available yet: `@PreFilter` and `@PostFilter`, OAuth2 clients other than the login, `@Order` on
  chains, ready-made handlers such as `SimpleUrlAuthenticationSuccessHandler`, and sessions shared
  between processes.
