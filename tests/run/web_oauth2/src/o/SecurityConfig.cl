module o;

import coil.boot.Bean;
import coil.boot.Configuration;
import coil.security.EnableWebSecurity;
import coil.security.HttpSecurity;
import coil.security.SecurityFilterChain;
import coil.security.SimpleGrantedAuthority;
import coil.security.jwt.JwtDecoder;
import coil.security.jwt.JwtDecoders;
import coil.security.oauth2.DefaultOAuth2User;
import coil.security.oauth2.DefaultOAuth2UserService;
import coil.security.oauth2.OAuth2User;
import coil.util.List;

@Configuration
@EnableWebSecurity
public class SecurityConfig {
    @Bean
    public SecurityFilterChain providerChain(HttpSecurity http) {
        return http.securityMatcher("/idp/**").csrf(csrf -> csrf.disable())
            .authorizeHttpRequests(auth -> auth.anyRequest().permitAll()).build();
    }

    @Bean
    public SecurityFilterChain api(HttpSecurity http) {
        return http.securityMatcher("/api/**").authorizeHttpRequests(auth -> auth.anyRequest().authenticated())
            .oauth2ResourceServer(server -> server.jwt(jwt -> {})).build();
    }

    @Bean
    public SecurityFilterChain web(HttpSecurity http) {
        return http.authorizeHttpRequests(auth -> auth.requestMatchers("/admin").hasRole("ADMIN").anyRequest().authenticated())
            .oauth2Login(login -> login
                .defaultSuccessUrl("/home")
                .userInfoEndpoint(info -> info.userService(request -> {
                    OAuth2User user = new DefaultOAuth2UserService().loadUser(request);
                    return new DefaultOAuth2User(List.of(new SimpleGrantedAuthority("ROLE_ADMIN")), user.getAttributes(), "id");
                })))
            .build();
    }

    @Bean
    public JwtDecoder decoder() {
        return token -> JwtDecoders.fromIssuerLocation(App.base + "/idp").decode(token);
    }
}
