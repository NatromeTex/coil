entry j.Main;

import coil.Logger;
import coil.security.jwt.Jwt;
import coil.security.jwt.JwsHeader;
import coil.security.jwt.JwtClaimsSet;
import coil.security.jwt.JwtDecoder;
import coil.security.jwt.JwtEncoder;
import coil.security.jwt.JwtEncoderParameters;
import coil.security.jwt.MacAlgorithm;
import coil.security.jwt.NimbusJwtDecoder;
import coil.security.jwt.NimbusJwtEncoder;
import coil.util.Instant;
import coil.util.List;
import coil.util.Map;

@Logger
public class Main {
    static final String SECRET = "0123456789abcdef0123456789abcdef";

    static void fails(String what, Runnable r) {
        try {
            r.run();
            log.info("{}: no exception", what);
        } catch (RuntimeException e) {
            log.info("{}: {}", what, e);
        }
    }

    static void main() {
        JwtEncoder encoder = NimbusJwtEncoder.withSecretKey(SECRET).build();
        JwtDecoder decoder = NimbusJwtDecoder.withSecretKey(SECRET).macAlgorithm(MacAlgorithm.HS256).build();

        // The same token as Python's hmac and json make
        JwtClaimsSet claims = JwtClaimsSet.builder()
            .issuer("coil")
            .subject("alice")
            .audience(List.of("web", "app"))
            .issuedAt(Instant.ofEpochSecond(1700000000))
            .expiresAt(Instant.ofEpochSecond(4102444800))
            .claim("role", "admin")
            .build();
        Jwt jwt = encoder.encode(JwtEncoderParameters.from(claims));
        log.info(jwt.getTokenValue());
        log.info("{} {} {}", jwt.getHeaders(), jwt.getSubject(), jwt.getExpiresAt());

        Jwt read = decoder.decode(jwt.getTokenValue());
        log.info("{} {} {} {}", read.getIssuer(), read.getSubject(), read.getAudience(), read.getIssuedAt());
        log.info("{} {} {}", read.getClaimAsString("role"), read.hasClaim("role"), read.hasClaim("missing"));
        log.info("{}", read.getClaims());

        // Made by another library: a typ header, a single audience, a Boolean claim
        Jwt other = decoder.decode("eyJhbGciOiJIUzI1NiIsInR5cCI6IkpXVCJ9.eyJzdWIiOiIxMjM0NTY3ODkwIiwibmFtZSI6IkpvaG4gRG9lIiwiaWF0IjoxNTE2MjM5MDIyLCJhZG1pbiI6dHJ1ZSwiYXVkIjoib25lIn0.AHvUyez4mYboOB0utWvUGmqSt5asmjvAmj9l_gJ2SZA");
        log.info("{} {} {} {}", other.getSubject(), other.getClaimAsBoolean("admin"), other.getAudience(), other.getIssuedAt());
        log.info("{} {}", other.getClaim("name"), other.getHeaders().get("typ"));

        // A header, and custom claims from a Map<Object, Object>
        Map<Object, Object> extra = new Map<Object, Object>();
        extra.put("scope", "read write");
        extra.put("level", 3);
        extra.put("tags", List.of("a", "b"));
        JwsHeader header = JwsHeader.with(MacAlgorithm.HS256).type("JWT").keyId("k1").build();
        JwtClaimsSet custom = JwtClaimsSet.builder().subject("bob").claims(extra).build();
        Jwt withHeader = encoder.encode(JwtEncoderParameters.from(header, custom));
        Jwt back = decoder.decode(withHeader.getTokenValue());
        log.info("{} {} {}", back.getHeaders(), back.getClaimAsStringList("tags"), back.getClaim("level"));
        log.info("{} {}", back.getClaimAsString("scope"), header.getKeyId());

        // HS512 with a 64-octet secret
        JwtEncoder hs512 = NimbusJwtEncoder.withSecretKey(SECRET + SECRET).algorithm(MacAlgorithm.HS512).build();
        String strong = hs512.encode(JwtEncoderParameters.from(JwtClaimsSet.builder().subject("carol").build())).getTokenValue();
        log.info(strong);
        log.info("{}", NimbusJwtDecoder.withSecretKey(SECRET + SECRET).macAlgorithm(MacAlgorithm.HS512).build()
            .decode(strong).getSubject());

        // Anything can be a JwtDecoder
        JwtDecoder fixed = token -> read;
        log.info("{}", fixed.decode("anything").getSubject());

        String token = jwt.getTokenValue();
        fails("expired", () -> decoder.decode("eyJhbGciOiJIUzI1NiJ9.eyJzdWIiOiJib2IiLCJleHAiOjEwMDAwMDAwMDB9.uisBme-N6ABMmKyXMWlTsoQwPIPdNg1ge3ViQ5CDnqM"));
        fails("not yet", () -> decoder.decode("eyJhbGciOiJIUzI1NiJ9.eyJzdWIiOiJib2IiLCJuYmYiOjQxMDI0NDQ4MDB9.wv5e1vLh2b0x1Utt3tR8bYwXN_xedJoFqhreUh4GAyg"));
        fails("signature", () -> decoder.decode(token.substring(0, token.length() - 2) + "AA"));
        fails("other secret", () -> NimbusJwtDecoder.withSecretKey(SECRET.toUpperCase()).build().decode(token));
        fails("algorithm", () -> decoder.decode(strong));
        fails("dots", () -> decoder.decode("abc"));
        fails("none", () -> decoder.decode("eyJhbGciOiJub25lIn0.eyJzdWIiOiJib2IifQ."));
        fails("json", () -> decoder.decode("bm90IGpzb24.eyJzdWIiOiJib2IifQ.abc"));
        fails("short key", () -> NimbusJwtEncoder.withSecretKey("short").build());
        fails("short key HS512", () -> NimbusJwtDecoder.withSecretKey(SECRET).macAlgorithm(MacAlgorithm.HS512).build());
        fails("empty claims", () -> JwtClaimsSet.builder().build());
        fails("null claim", () -> JwtClaimsSet.builder().claim("x", null));
        try {
            decoder.decode("abc");
        } catch (JwtException e) {
            log.info("caught as JwtException: {}", e.getMessage());
        }
        log.info("{} {}", MacAlgorithm.HS256 == MacAlgorithm.HS256, MacAlgorithm.HS384.getName());
    }
}
