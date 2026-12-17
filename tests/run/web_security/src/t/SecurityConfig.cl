module t;

import coil.boot.Bean;
import coil.boot.Configuration;
import coil.http.HttpMethod;
import coil.security.BCryptPasswordEncoder;
import coil.security.Customizer;
import coil.security.EnableMethodSecurity;
import coil.security.EnableWebSecurity;
import coil.security.HttpSecurity;
import coil.security.InMemoryUserDetailsManager;
import coil.security.PasswordEncoder;
import coil.security.SecurityFilterChain;
import coil.security.User;
import coil.security.UserDetails;
import coil.security.UserDetailsService;
import coil.security.UsernamePasswordAuthenticationFilter;

@Configuration
@EnableWebSecurity
@EnableMethodSecurity(securedEnabled = true)
public class SecurityConfig {
    @Bean
    public SecurityFilterChain filterChain(HttpSecurity http) throws Exception {
        http.authorizeHttpRequests(auth -> auth
                .requestMatchers("/public/**").permitAll()
                .requestMatchers(HttpMethod.DELETE, "/notes/**").hasRole("ADMIN")
                .requestMatchers("/admin/**").hasRole("ADMIN")
                .anyRequest().authenticated())
            .httpBasic(Customizer.withDefaults())
            .formLogin(Customizer.withDefaults())
            .csrf(csrf -> csrf.ignoringRequestMatchers("/api/**", "/notes/**"))
            .addFilterBefore(new TraceFilter(), UsernamePasswordAuthenticationFilter.class);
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
        return new BCryptPasswordEncoder(4);
    }
}
