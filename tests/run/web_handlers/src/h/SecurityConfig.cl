module h;

import coil.Logger;
import coil.boot.Bean;
import coil.boot.Configuration;
import coil.security.EnableMethodSecurity;
import coil.security.EnableWebSecurity;
import coil.security.HttpSecurity;
import coil.security.HttpStatusEntryPoint;
import coil.security.HttpStatusReturningLogoutSuccessHandler;
import coil.security.InMemoryUserDetailsManager;
import coil.security.SecurityFilterChain;
import coil.security.User;
import coil.security.UserDetailsService;

@Configuration
@EnableWebSecurity
@EnableMethodSecurity
@Logger
public class SecurityConfig {
    // HTTP Basic with the ready-made parts.
    @Bean
    public SecurityFilterChain plain(HttpSecurity http) {
        return http.securityMatcher("/plain/**")
            .authorizeHttpRequests(auth -> auth.requestMatchers("/plain/admin").hasRole("ADMIN").anyRequest().authenticated())
            .httpBasic(basic -> basic.authenticationEntryPoint(new HttpStatusEntryPoint(418)))
            .exceptionHandling(e -> e.accessDeniedPage("/plain/denied"))
            .build();
    }

    @Bean
    public SecurityFilterChain chain(HttpSecurity http, JsonEntryPoint entryPoint) {
        return http
            .authorizeHttpRequests(auth -> auth
                .requestMatchers("/admin/**").hasRole("ADMIN")
                .anyRequest().authenticated())
            .httpBasic(basic -> basic.authenticationEntryPoint(entryPoint))
            .formLogin(form -> form
                .successHandler((request, response, auth) -> response.getWriter().write("welcome " + auth.getName()))
                .failureHandler((request, response, e) -> {
                    response.setStatus(401);
                    response.getWriter().write(request.getParameter("username") + ": " + e.getMessage()
                        + (e instanceof BadCredentialsException ? " (credentials)" : ""));
                }))
            .logout(logout -> logout
                .addLogoutHandler((request, response, auth) -> log.info("bye {}", auth == null ? "nobody" : auth.getName()))
                .logoutSuccessHandler(new HttpStatusReturningLogoutSuccessHandler(204)))
            .exceptionHandling(e -> e
                .authenticationEntryPoint(entryPoint)
                .accessDeniedHandler((request, response, denied) -> {
                    response.setStatus(403);
                    response.getWriter().write("denied: " + denied);
                }))
            .build();
    }

    @Bean
    public UserDetailsService users() {
        return new InMemoryUserDetailsManager(
            User.withUsername("ann").password("{noop}secret").roles("USER").build(),
            User.withUsername("bob").password("{noop}admin").roles("USER", "ADMIN").build());
    }
}
