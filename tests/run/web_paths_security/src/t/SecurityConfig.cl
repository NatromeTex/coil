module t;

import coil.boot.Bean;
import coil.boot.Configuration;
import coil.security.Customizer;
import coil.security.EnableWebSecurity;
import coil.security.HttpSecurity;
import coil.security.SecurityFilterChain;

// Request matchers see the path as routes do: percent-decoded, with variables
// inside segments.
@Configuration
@EnableWebSecurity
public class SecurityConfig {
    @Bean
    public SecurityFilterChain filterChain(HttpSecurity http) throws Exception {
        http.authorizeHttpRequests(auth -> auth
                .requestMatchers("/admin/**").denyAll()
                .requestMatchers("/poster/{id}.avif").denyAll()
                .requestMatchers("/movie/{id}/segment-{n}.ts").denyAll()
                .anyRequest().permitAll())
            .httpBasic(Customizer.withDefaults());
        return http.build();
    }
}
