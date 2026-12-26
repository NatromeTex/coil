entry k.Main;

import coil.Logger;
import coil.boot.Application;
import coil.boot.CoilApplication;
import coil.security.ECGenParameterSpec;
import coil.security.KeyFactory;
import coil.security.KeyPair;
import coil.security.KeyPairGenerator;
import coil.security.PKCS8EncodedKeySpec;
import coil.security.PrivateKey;
import coil.security.PublicKey;
import coil.security.Signature;
import coil.security.X509EncodedKeySpec;
import coil.security.jwt.JwsHeader;
import coil.security.jwt.Jwt;
import coil.security.jwt.JwtClaimsSet;
import coil.security.jwt.JwtDecoder;
import coil.security.jwt.JwtEncoder;
import coil.security.jwt.JwtEncoderParameters;
import coil.security.jwt.NimbusJwtDecoder;
import coil.security.jwt.NimbusJwtEncoder;
import coil.security.jwt.SignatureAlgorithm;
import coil.util.List;

@Logger
@Application
public class Main {
    static final JwtClaimsSet CLAIMS = JwtClaimsSet.builder().subject("ann").build();

    static void fails(String what, Runnable r) {
        try {
            r.run();
            log.info("{}: no exception", what);
        } catch (RuntimeException e) {
            log.info("{}: {}", what, e);
        }
    }

    static void main() {
        KeyPairGenerator generator = KeyPairGenerator.getInstance("RSA");
        generator.initialize(2048);
        KeyPair rsa = generator.generateKeyPair();
        signatures(rsa);
        openssl();
        tokens(rsa);
        errors(rsa);
    }

    static PublicKey pub(String family, String key) {
        return KeyFactory.getInstance(family).generatePublic(new X509EncodedKeySpec(key));
    }

    static PrivateKey priv(String family, String key) {
        return KeyFactory.getInstance(family).generatePrivate(new PKCS8EncodedKeySpec(key));
    }

    static String sign(String algorithm, PrivateKey key, String text) {
        Signature s = Signature.getInstance(algorithm);
        s.initSign(key);
        s.update(text);
        return s.sign();
    }

    static Boolean verify(String algorithm, PublicKey key, String text, String signature) {
        Signature s = Signature.getInstance(algorithm);
        s.initVerify(key);
        s.update(text);
        return s.verify(signature);
    }

    static void check(String algorithm, KeyPair pair) {
        String signature = sign(algorithm, pair.getPrivate(), "pay 5 euros");
        log.info("{} {}: {} {} {}", Signature.getInstance(algorithm).getAlgorithm(), pair.getPublic().getAlgorithm(),
            verify(algorithm, pair.getPublic(), "pay 5 euros", signature),
            verify(algorithm, pair.getPublic(), "pay 9 euros", signature),
            verify(algorithm, pair.getPublic(), "pay 5 euros", "AAAA"));
    }

    static void signatures(KeyPair rsa) {
        log.info("-- signatures");
        for (String name : List.of("SHA256withRSA", "SHA384withRSA", "sha512withrsa")) check(name, rsa);
        KeyPairGenerator ec = KeyPairGenerator.getInstance("EC");
        log.info("{} {}", rsa, ec.generateKeyPair().getPublic().getParams());
        for (String curve : List.of("secp256r1", "secp384r1", "secp521r1")) {
            ec.initialize(new ECGenParameterSpec(curve));
            KeyPair pair = ec.generateKeyPair();
            log.info("{} {}", pair.getPublic().getParams(), pair.getPrivate().getFormat());
            for (String name : List.of("SHA256withECDSA", "SHA512withECDSA", "SHA384withECDSAinP1363Format")) check(name, pair);
            log.info("same keys: {} {}", pub("EC", pair.getPublic().getEncoded()).equals(pair.getPublic()),
                priv("EC", pair.getPrivate().getEncoded()).equals(pair.getPrivate()));
        }
        ec.initialize(256);
        log.info("{}", ec.generateKeyPair().getPublic().getParams());
        log.info("{} {}", rsa.getPublic().getParams(), priv("RSA", rsa.getPrivate().getEncoded()).equals(rsa.getPrivate()));
    }

    static void theirEc(String algorithm, String pub, String priv, String signature) {
        PublicKey key = pub("EC", pub);
        PrivateKey secret = priv("EC", priv);
        log.info("{}: {} {} {} {}", key.getParams(), verify(algorithm, key, OpenSsl.TEXT, signature),
            verify(algorithm, key, "mine", sign(algorithm, secret, "mine")),
            key.getEncoded().equals(pub), secret.getEncoded().equals(priv));
    }

    static void openssl() {
        log.info("-- OpenSSL");
        PrivateKey secret = priv("RSA", OpenSsl.RSA_PRIVATE_PEM);
        PublicKey key = pub("RSA", OpenSsl.RSA_PUBLIC);
        log.info("RSA: {} {} {} {}", verify("SHA256withRSA", key, OpenSsl.TEXT, OpenSsl.RSA_SHA256),
            sign("SHA512withRSA", secret, OpenSsl.TEXT).equals(OpenSsl.RSA_SHA512),
            key.getEncoded().equals(OpenSsl.RSA_PUBLIC), secret.getEncoded().equals(OpenSsl.RSA_PRIVATE));
        theirEc("SHA256withECDSA", OpenSsl.EC256_PUBLIC, OpenSsl.EC256_PRIVATE, OpenSsl.EC256_SIGNATURE);
        theirEc("SHA384withECDSA", OpenSsl.EC384_PUBLIC, OpenSsl.EC384_PRIVATE, OpenSsl.EC384_SIGNATURE);
        theirEc("SHA512withECDSA", OpenSsl.EC521_PUBLIC, OpenSsl.EC521_PRIVATE, OpenSsl.EC521_SIGNATURE);
    }

    static JwtDecoder decoder(PublicKey key, SignatureAlgorithm algorithm) {
        return NimbusJwtDecoder.withPublicKey(key).signatureAlgorithm(algorithm).build();
    }

    static void token(KeyPair pair, SignatureAlgorithm algorithm) {
        JwtEncoder encoder = NimbusJwtEncoder.withKeyPair(pair.getPublic(), pair.getPrivate()).algorithm(algorithm).build();
        String token = encoder.encode(JwtEncoderParameters.from(CLAIMS)).getTokenValue();
        Jwt jwt = decoder(pair.getPublic(), algorithm).decode(token);
        log.info("{} {} {}", jwt.getHeaders(), jwt.getSubject(), token.length());
    }

    static void tokens(KeyPair rsa) {
        log.info("-- tokens");
        for (SignatureAlgorithm a : List.of(SignatureAlgorithm.RS256, SignatureAlgorithm.RS384, SignatureAlgorithm.RS512,
            SignatureAlgorithm.PS256, SignatureAlgorithm.PS384, SignatureAlgorithm.PS512)) token(rsa, a);
        PublicKey p256 = pub("EC", OpenSsl.EC256_PUBLIC);
        PublicKey p521 = pub("EC", OpenSsl.EC521_PUBLIC);
        token(new KeyPair(p256, priv("EC", OpenSsl.EC256_PRIVATE)), SignatureAlgorithm.ES256);
        token(new KeyPair(pub("EC", OpenSsl.EC384_PUBLIC), priv("EC", OpenSsl.EC384_PRIVATE)), SignatureAlgorithm.ES384);
        token(new KeyPair(p521, priv("EC", OpenSsl.EC521_PRIVATE)), SignatureAlgorithm.ES512);

        PublicKey key = pub("RSA", OpenSsl.RSA_PUBLIC);
        JwtDecoder rs256 = NimbusJwtDecoder.withPublicKey(key).build();
        log.info("OpenSSL's: {} {} {} {}", rs256.decode(OpenSsl.RS256).getSubject(),
            decoder(key, SignatureAlgorithm.PS384).decode(OpenSsl.PS384).getSubject(),
            NimbusJwtDecoder.withPublicKey(p256).build().decode(OpenSsl.ES256).getSubject(),
            NimbusJwtDecoder.withPublicKey(p521).build().decode(OpenSsl.ES512).getSubject());

        fails("PS384 token, RS256 decoder", () -> rs256.decode(OpenSsl.PS384));
        fails("no signature", () -> rs256.decode(OpenSsl.NONE));
        fails("another key", () -> NimbusJwtDecoder.withPublicKey(rsa.getPublic()).build().decode(OpenSsl.RS256));
        fails("HMAC with the public key", () -> {
            JwtEncoder mac = NimbusJwtEncoder.withSecretKey(OpenSsl.RSA_PUBLIC).build();
            rs256.decode(mac.encode(JwtEncoderParameters.from(CLAIMS)).getTokenValue());
        });
        fails("ES256 with RSA", () -> decoder(key, SignatureAlgorithm.ES256));
        fails("ES256 with P-521", () -> decoder(p521, SignatureAlgorithm.ES256));
        fails("not a pair", () -> NimbusJwtEncoder.withKeyPair(key, rsa.getPrivate()).build());
        fails("PS256 header, RS256 encoder", () -> NimbusJwtEncoder.withKeyPair(rsa.getPublic(), rsa.getPrivate()).build()
            .encode(JwtEncoderParameters.from(JwsHeader.with(SignatureAlgorithm.PS256).build(), CLAIMS)));
    }

    static void errors(KeyPair rsa) {
        log.info("-- errors");
        fails("1024 bits", () -> KeyPairGenerator.getInstance("RSA").initialize(1024));
        fails("curve size", () -> KeyPairGenerator.getInstance("EC").initialize(224));
        fails("curve", () -> KeyPairGenerator.getInstance("EC").initialize(new ECGenParameterSpec("secp256k1")));
        fails("curve for RSA", () -> KeyPairGenerator.getInstance("RSA").initialize(new ECGenParameterSpec("secp256r1")));
        fails("MD5", () -> Signature.getInstance("MD5withRSA"));
        fails("EC key for RSA", () -> Signature.getInstance("SHA256withRSA").initVerify(pub("EC", OpenSsl.EC256_PUBLIC)));
        fails("RSA key for EC", () -> Signature.getInstance("SHA256withECDSA").initSign(rsa.getPrivate()));
        fails("short RSA key", () -> pub("RSA", OpenSsl.SMALL_PUBLIC));
        fails("unknown curve", () -> pub("EC", OpenSsl.K1_PUBLIC));
        fails("RSA key as EC", () -> pub("EC", OpenSsl.RSA_PUBLIC));
    }
}
