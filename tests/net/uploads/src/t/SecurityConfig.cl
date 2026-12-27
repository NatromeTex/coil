module t;

import coil.boot.Bean;
import coil.boot.Configuration;
import coil.lang.Exception;
import coil.security.Customizer;
import coil.security.EnableWebSecurity;
import coil.security.HttpSecurity;
import coil.security.HttpStatusEntryPoint;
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
        http.authorizeHttpRequests(auth -> auth
                .requestMatchers("/private/**").authenticated()
                .requestMatchers("/admin/**").hasRole("ADMIN")
                .anyRequest().permitAll())
            .csrf(csrf -> csrf.disable())
            .httpBasic(Customizer.withDefaults())
            .formLogin(Customizer.withDefaults())
            .exceptionHandling(e -> e.authenticationEntryPoint(new HttpStatusEntryPoint(401)));
        return http.build();
    }

    @Bean
    public UserDetailsService users() {
        UserDetails ann = User.withUsername("ann").password("{noop}secret").roles("USER").build();
        return new InMemoryUserDetailsManager(ann);
    }
}
