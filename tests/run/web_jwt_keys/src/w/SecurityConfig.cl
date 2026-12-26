module w;

import coil.boot.Bean;
import coil.boot.Configuration;
import coil.boot.Value;
import coil.security.AbstractHttpConfigurer;
import coil.security.HttpSecurity;
import coil.security.KeyFactory;
import coil.security.KeyPair;
import coil.security.PKCS8EncodedKeySpec;
import coil.security.SecurityFilterChain;
import coil.security.SessionCreationPolicy;
import coil.security.X509EncodedKeySpec;
import coil.security.jwt.JwtDecoder;
import coil.security.jwt.JwtEncoder;
import coil.security.jwt.NimbusJwtDecoder;
import coil.security.jwt.NimbusJwtEncoder;

@Configuration
public class SecurityConfig {
    @Bean
    public KeyPair keys(@Value("${jwt.public-key}") String pub, @Value("${jwt.private-key}") String priv) {
        KeyFactory factory = KeyFactory.getInstance("ML-DSA");
        return new KeyPair(factory.generatePublic(new X509EncodedKeySpec(pub)),
            factory.generatePrivate(new PKCS8EncodedKeySpec(priv)));
    }

    @Bean
    public JwtEncoder encoder(KeyPair keys) {
        return NimbusJwtEncoder.withKeyPair(keys.getPublic(), keys.getPrivate()).build();
    }

    @Bean
    public JwtDecoder decoder(KeyPair keys) {
        return NimbusJwtDecoder.withPublicKey(keys.getPublic()).build();
    }

    @Bean
    public SecurityFilterChain chain(HttpSecurity http) {
        return http
            .csrf(AbstractHttpConfigurer::disable)
            .sessionManagement(s -> s.sessionCreationPolicy(SessionCreationPolicy.STATELESS))
            .authorizeHttpRequests(auth -> auth.requestMatchers("/token").permitAll().anyRequest().authenticated())
            .oauth2ResourceServer(o -> o.jwt(j -> {}))
            .build();
    }
}
