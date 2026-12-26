module m;

import coil.boot.Bean;
import coil.boot.Configuration;
import coil.security.Customizer;
import coil.security.EnableMethodSecurity;
import coil.security.EnableWebSecurity;
import coil.security.HttpSecurity;
import coil.security.InMemoryUserDetailsManager;
import coil.security.SecurityFilterChain;
import coil.security.User;
import coil.security.UserDetailsService;

@Configuration
@EnableWebSecurity
@EnableMethodSecurity
public class SecurityConfig {
    @Bean
    public SecurityFilterChain chain(HttpSecurity http) {
        return http
            .authorizeHttpRequests(auth -> auth
                .requestMatchers("/change").fullyAuthenticated()
                .requestMatchers("/again").rememberMe()
                .anyRequest().authenticated())
            .formLogin(Customizer.withDefaults())
            .csrf(csrf -> csrf.disable())
            .rememberMe(remember -> remember.key("a secret").tokenValiditySeconds(3600))
            .build();
    }

    @Bean
    public InMemoryUserDetailsManager users() {
        return new InMemoryUserDetailsManager(User.withUsername("ann").password("{noop}secret").roles("USER").build());
    }
}
