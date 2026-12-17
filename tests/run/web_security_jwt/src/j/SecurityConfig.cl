module j;

import coil.boot.Bean;
import coil.boot.Configuration;
import coil.security.AbstractHttpConfigurer;
import coil.security.AuthenticationConfiguration;
import coil.security.AuthenticationManager;
import coil.security.HttpSecurity;
import coil.security.InMemoryUserDetailsManager;
import coil.security.User;
import coil.security.UserDetailsService;
import coil.security.SecurityFilterChain;
import coil.security.SessionCreationPolicy;
import coil.security.jwt.JwtAuthenticationConverter;
import coil.security.jwt.JwtDecoder;
import coil.security.jwt.JwtEncoder;
import coil.security.jwt.JwtGrantedAuthoritiesConverter;
import coil.security.jwt.NimbusJwtDecoder;
import coil.security.jwt.NimbusJwtEncoder;

@Configuration
public class SecurityConfig {
    static final String SECRET = "0123456789abcdef0123456789abcdef";

    @Bean
    public SecurityFilterChain api(HttpSecurity http) {
        return http
            .csrf(AbstractHttpConfigurer::disable)
            .sessionManagement(s -> s.sessionCreationPolicy(SessionCreationPolicy.STATELESS))
            .authorizeHttpRequests(auth -> auth
                .requestMatchers("/token").permitAll()
                .requestMatchers("/admin").hasAuthority("ROLE_ADMIN")
                .anyRequest().authenticated())
            .oauth2ResourceServer(o -> o.jwt(jwt -> jwt.jwtAuthenticationConverter(converter())))
            .build();
    }

    JwtAuthenticationConverter converter() {
        JwtGrantedAuthoritiesConverter authorities = new JwtGrantedAuthoritiesConverter();
        authorities.setAuthoritiesClaimName("roles");
        authorities.setAuthorityPrefix("ROLE_");
        JwtAuthenticationConverter converter = new JwtAuthenticationConverter();
        converter.setJwtGrantedAuthoritiesConverter(authorities);
        return converter;
    }

    @Bean
    public AuthenticationManager authenticationManager(AuthenticationConfiguration config) {
        return config.getAuthenticationManager();
    }

    @Bean
    public UserDetailsService users() {
        return new InMemoryUserDetailsManager(
            User.withUsername("carol").password("{noop}pw").roles("USER").build(),
            User.withUsername("dave").password("{noop}pw").roles("USER", "ADMIN").build());
    }

    @Bean
    public JwtEncoder jwtEncoder() {
        return NimbusJwtEncoder.withSecretKey(SECRET).build();
    }

    @Bean
    public JwtDecoder jwtDecoder() {
        return NimbusJwtDecoder.withSecretKey(SECRET).build();
    }
}
