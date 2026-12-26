entry j.Main;

import coil.Logger;
import coil.security.ECGenParameterSpec;
import coil.security.KeyPair;
import coil.security.KeyPairGenerator;
import coil.security.jwt.AKPKey;
import coil.security.jwt.ECKey;
import coil.security.jwt.ImmutableJWKSet;
import coil.security.jwt.JWK;
import coil.security.jwt.JWKSet;
import coil.security.jwt.JwsHeader;
import coil.security.jwt.Jwt;
import coil.security.jwt.JwtAudienceValidator;
import coil.security.jwt.JwtClaimValidator;
import coil.security.jwt.JwtClaimsSet;
import coil.security.jwt.JwtDecoder;
import coil.security.jwt.JwtEncoder;
import coil.security.jwt.JwtEncoderParameters;
import coil.security.jwt.JwtIssuerValidator;
import coil.security.jwt.JwtTimestampValidator;
import coil.security.jwt.JwtValidators;
import coil.security.jwt.NimbusJwtDecoder;
import coil.security.jwt.NimbusJwtEncoder;
import coil.security.jwt.RSAKey;
import coil.security.jwt.SignatureAlgorithm;
import coil.security.oauth2.DelegatingOAuth2TokenValidator;
import coil.security.oauth2.OAuth2Error;
import coil.security.oauth2.OAuth2TokenValidator;
import coil.security.oauth2.OAuth2TokenValidatorResult;
import coil.util.Duration;
import coil.util.Instant;
import coil.util.List;

@Logger
public class Main {
    static final String SECRET = "0123456789abcdef0123456789abcdef";

    static KeyPair keys(String family, String curve) {
        KeyPairGenerator g = KeyPairGenerator.getInstance(family);
        if (curve != null) g.initialize(new ECGenParameterSpec(curve));
        return g.generateKeyPair();
    }

    static String token(JwtClaimsSet claims) {
        return NimbusJwtEncoder.withSecretKey(SECRET).build().encode(JwtEncoderParameters.from(claims)).getTokenValue();
    }

    static void check(String what, OAuth2TokenValidator<Jwt> validator, String token) {
        NimbusJwtDecoder decoder = NimbusJwtDecoder.withSecretKey(SECRET).build();
        if (validator != null) decoder.setJwtValidator(validator);
        try {
            log.info("{}: ok {}", what, decoder.decode(token).getSubject());
        } catch (JwtValidationException e) {
            log.info("{}: {}", what, e.getMessage());
        }
    }

    static void validators() {
        String good = token(JwtClaimsSet.builder().subject("ann").issuer("https://a").audience(List.of("shop", "api"))
            .claim("level", 3).build());
        check("default", null, good);
        check("issuer", JwtValidators.createDefaultWithIssuer("https://a"), good);
        check("other issuer", JwtValidators.createDefaultWithIssuer("https://b"), good);
        check("audience", new JwtAudienceValidator("api"), good);
        check("other audience", new JwtAudienceValidator("web"), good);
        check("claim", new JwtClaimValidator<Int>("level", l -> l != null && l > 2), good);
        check("claim too low", new JwtClaimValidator<Int>("level", l -> l != null && l > 3), good);
        check("claim of another type", new JwtClaimValidator<String>("level", l -> true), good);
        check("missing claim", new JwtClaimValidator<String>("nope", l -> l != null), good);
        check("lambda", jwt -> jwt.getSubject().equals("bob") ? OAuth2TokenValidatorResult.success()
            : OAuth2TokenValidatorResult.failure(new OAuth2Error("custom", "only bob", null)), good);
        check("several", JwtValidators.createDefaultWithValidators(new JwtIssuerValidator("https://a"),
            new JwtAudienceValidator("web")), good);
        String old = token(JwtClaimsSet.builder().subject("ann").expiresAt(Instant.now().minusSeconds(90)).build());
        check("skew", new JwtTimestampValidator(Duration.ofMinutes(5)), old);
        try {
            NimbusJwtDecoder.withSecretKey(SECRET).build().decode(old);
        } catch (JwtException e) {
            log.info("expired: {}", e.getMessage().contains("Jwt expired at"));
        }
        OAuth2TokenValidator<Jwt> both = new DelegatingOAuth2TokenValidator<Jwt>(new JwtIssuerValidator("x"),
            new JwtAudienceValidator("y"));
        Jwt jwt = NimbusJwtDecoder.withSecretKey(SECRET).build().decode(good);
        log.info("{}", both.validate(jwt).getErrors());
    }

    static String decode(JwtDecoder decoder, String token) {
        try {
            Jwt jwt = decoder.decode(token);
            return jwt.getSubject() + " " + jwt.getHeaders().get("kid");
        } catch (JwtException e) {
            return e.getMessage();
        }
    }

    static String encode(JwtEncoder encoder, JwsHeader header) {
        JwtClaimsSet claims = JwtClaimsSet.builder().subject("ann").build();
        try {
            return encoder.encode(header == null ? JwtEncoderParameters.from(claims)
                : JwtEncoderParameters.from(header, claims)).getTokenValue();
        } catch (JwtEncodingException e) {
            return e.getMessage();
        }
    }

    static void sets() {
        KeyPair a = keys("EC", "secp256r1");
        KeyPair b = keys("EC", "secp256r1");
        KeyPair c = keys("ML-DSA", null);
        ECKey first = new ECKey.Builder(a.getPublic()).privateKey(a.getPrivate()).keyID("a").keyUse("sig")
            .algorithm(SignatureAlgorithm.ES256).build();
        ECKey second = new ECKey.Builder(b.getPublic()).privateKey(b.getPrivate()).keyID("b").build();
        AKPKey third = new AKPKey.Builder(c.getPublic()).privateKey(c.getPrivate()).keyID("c").build();
        JWKSet set = new JWKSet(first, second, third);

        JwtEncoder encoder = new NimbusJwtEncoder(new ImmutableJWKSet(set));
        JWKSet shared = JWKSet.parse(set.toString());
        log.info("{} keys, private {} {}", shared.getKeys().size(), shared.getKeyByKeyId("a").isPrivate(),
            JWK.parse(first.toJSONString()).isPrivate());
        log.info("{} {}", set.toJSONObject().containsKey("keys"), set.toString().contains("\"d\""));
        JwtDecoder decoder = NimbusJwtDecoder.withJwkSource(new ImmutableJWKSet(shared)).build();
        JwsHeader withB = JwsHeader.with(SignatureAlgorithm.ES256).keyId("b").build();
        String token = encode(encoder, withB);
        log.info(decode(decoder, token));
        log.info(decode(decoder, encode(encoder, JwsHeader.with(SignatureAlgorithm.ML_DSA_65).build())));
        log.info(encode(encoder, JwsHeader.with(SignatureAlgorithm.ES256).build()));
        log.info(encode(encoder, JwsHeader.with(SignatureAlgorithm.RS256).build()));
        log.info(encode(encoder, JwsHeader.with(SignatureAlgorithm.ES256).keyId("c").build()));

        JwtDecoder onlyA = NimbusJwtDecoder.withJwkSource(new ImmutableJWKSet(new JWKSet(first))).build();
        log.info(decode(onlyA, token));
        JwtDecoder onlyPq = NimbusJwtDecoder.withJwkSource(new ImmutableJWKSet(shared))
            .jwsAlgorithm(SignatureAlgorithm.ML_DSA_65).build();
        log.info(decode(onlyPq, token));
        // A token signed with HMAC and a public key as the secret is not taken for one of the key's.
        log.info(decode(decoder, token(JwtClaimsSet.builder().subject("eve").build())));
    }

    // The keys of RFC 7517, appendix A.1, and one of a kind that isn't known.
    static void known() {
        JWKSet set = JWKSet.parse("{\"keys\":[{\"kty\":\"EC\",\"crv\":\"P-256\","
            + "\"x\":\"MKBCTNIcKUSDii11ySs3526iDZ8AiTo7Tu6KPAqv7D4\",\"y\":\"4Etl6SRW2YiLUrN5vfvVHuhp7x8PxltmWWlbbM4IFyM\","
            + "\"use\":\"enc\",\"kid\":\"1\"},{\"kty\":\"RSA\",\"n\":\"0vx7agoebGcQSuuPiLJXZptN9nndrQmbXEps2aiAFbWhM78LhWx"
            + "4cbbfAAtVT86zwu1RK7aPFFxuhDR1L6tSoc_BJECPebWKRXjBZCiFV4n3oknjhMstn64tZ_2W-5JsGY4Hc5n9yBXArwl93lqt7_RN5w6Cf0"
            + "h4QyQ5v-65YGjQR0_FDW2QvzqY368QQMicAtaSqzs8KJZgnYb9c7d0zgdAZHzu6qMQvRL5hajrn1n91CbOpbISD08qNLyrdkt-bFTWhAI4v"
            + "MQFh6WeZu0fM4lFd2NcRwr3XPksINHaQ-G_xBniIqbw0Ls1jF44-csFCur-kEgU8awapJzKnqDKgw\",\"e\":\"AQAB\",\"alg\":\"RS256\","
            + "\"kid\":\"2011-04-29\"},{\"kty\":\"oct\",\"k\":\"AAAA\"}]}");
        for (JWK k : set.getKeys()) {
            log.info("{} {} {} {} {}", k.getKeyID(), k.getKeyType(), k.getKeyUse(), k.getAlgorithm(), k.toPublicKey().getAlgorithm());
        }
        log.info("{}", set.getKeyByKeyId("1"));
        RSAKey rsa = new RSAKey.Builder(set.getKeyByKeyId("2011-04-29").toPublicKey()).keyID("again").build();
        log.info("{}", rsa.toJSONObject().get("n").equals(set.getKeyByKeyId("2011-04-29").toJSONObject().get("n")));
        try {
            new ECKey.Builder(rsa.toPublicKey());
        } catch (IllegalArgumentException e) {
            log.info(e.getMessage());
        }
        for (String bad : List.of("[]", "{}", "{\"kty\":\"EC\",\"crv\":\"P-256\",\"x\":\"AAAA\",\"y\":\"AAAA\"}", "{\"kty\":\"oct\"}")) {
            try {
                log.info("{}", JWK.parse(bad));
            } catch (Exception e) {
                log.info("{}", e);
            }
        }
    }

    static void main() {
        validators();
        sets();
        known();
    }
}
