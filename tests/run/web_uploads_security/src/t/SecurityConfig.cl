module t;

import coil.boot.Bean;
import coil.boot.Configuration;
import coil.lang.Exception;
import coil.security.CookieCsrfTokenRepository;
import coil.security.Customizer;
import coil.security.EnableWebSecurity;
import coil.security.HttpSecurity;
import coil.security.InMemoryUserDetailsManager;
import coil.security.SecurityFilterChain;
import coil.security.User;
import coil.security.UserDetails;
import coil.security.UserDetailsService;

@Configuration
@EnableWebSecurity
public class SecurityConfig {
    @Bean
    public SecurityFilterChain filterChain(HttpSecurity http) throws Exception {
        http.authorizeHttpRequests(auth -> auth.requestMatchers("/open").permitAll().anyRequest().authenticated())
            .csrf(csrf -> csrf.csrfTokenRepository(CookieCsrfTokenRepository.withHttpOnlyFalse()))
            .httpBasic(Customizer.withDefaults());
        return http.build();
    }

    @Bean
    public UserDetailsService users() {
        UserDetails ann = User.withUsername("ann").password("{noop}secret").roles("USER").build();
        return new InMemoryUserDetailsManager(ann);
    }
}
