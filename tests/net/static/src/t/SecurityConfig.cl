module t;

import coil.boot.Bean;
import coil.boot.Configuration;
import coil.lang.Exception;
import coil.security.Customizer;
import coil.security.EnableWebSecurity;
import coil.security.HttpSecurity;
import coil.security.InMemoryUserDetailsManager;
import coil.security.PasswordEncoder;
import coil.security.PasswordEncoderFactories;
import coil.security.SecurityFilterChain;
import coil.security.User;
import coil.security.UserDetails;
import coil.security.UserDetailsService;

@Configuration
@EnableWebSecurity
public class SecurityConfig {
    @Bean
    public SecurityFilterChain filterChain(HttpSecurity http) throws Exception {
        http.authorizeHttpRequests(auth -> auth
                .requestMatchers("/media/private-folder/**", "/media/locked-document.txt").authenticated()
                .anyRequest().permitAll())
            .csrf(csrf -> csrf.disable())
            .cors(Customizer.withDefaults())
            .httpBasic(Customizer.withDefaults());
        return http.build();
    }

    @Bean
    public UserDetailsService users(PasswordEncoder encoder) {
        UserDetails ann = User.withUsername("ann").password(encoder.encode("secret")).roles("USER").build();
        return new InMemoryUserDetailsManager(ann);
    }

    @Bean
    public PasswordEncoder passwordEncoder() {
        return PasswordEncoderFactories.createDelegatingPasswordEncoder();
    }
}
