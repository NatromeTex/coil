module t;

import coil.boot.Bean;
import coil.boot.Configuration;
import coil.http.HttpMethod;
import coil.security.Customizer;
import coil.security.EnableWebSecurity;
import coil.security.HttpSecurity;
import coil.security.InMemoryUserDetailsManager;
import coil.security.SecurityFilterChain;
import coil.security.User;
import coil.security.UserDetailsService;
import coil.util.List;
import coil.web.CorsConfiguration;
import coil.web.CorsConfigurationSource;
import coil.web.UrlBasedCorsConfigurationSource;

@Configuration
@EnableWebSecurity
public class SecurityConfig {
    // Preflight requests carry no credentials: cors() answers them before the login.
    @Bean
    public SecurityFilterChain filterChain(HttpSecurity http) throws Exception {
        http.securityMatcher("/api/**", "/public/**")
            .cors(Customizer.withDefaults())
            .authorizeHttpRequests(auth -> auth
                .requestMatchers("/public/**").permitAll()
                .anyRequest().authenticated())
            .httpBasic(Customizer.withDefaults())
            .csrf(csrf -> csrf.disable());
        return http.build();
    }

    // cors() is on by itself with one CorsConfigurationSource bean. Without it,
    // a preflight needs a login like any other request.
    @Bean
    public SecurityFilterChain strictChain(HttpSecurity http) throws Exception {
        http.securityMatcher("/strict/**")
            .cors(cors -> cors.disable())
            .authorizeHttpRequests(auth -> auth.anyRequest().authenticated())
            .httpBasic(Customizer.withDefaults());
        return http.build();
    }

    @Bean
    public CorsConfigurationSource corsConfigurationSource() {
        CorsConfiguration api = new CorsConfiguration();
        api.setAllowedOrigins(List.of("https://app.example.com"));
        api.setAllowedMethods(List.of("GET", "POST"));
        api.addAllowedHeader("Authorization");
        api.addAllowedHeader("Content-Type");
        api.setAllowCredentials(true);
        api.setMaxAge(3600);
        CorsConfiguration open = new CorsConfiguration().applyPermitDefaultValues();
        UrlBasedCorsConfigurationSource source = new UrlBasedCorsConfigurationSource();
        source.registerCorsConfiguration("/api/**", api);
        source.registerCorsConfiguration("/public/**", open);
        return source;
    }

    @Bean
    public UserDetailsService users() {
        return new InMemoryUserDetailsManager(User.withDefaultPasswordEncoder().username("ann").password("secret")
            .roles("USER").build());
    }
}
