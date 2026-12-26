entry q.Main;

import coil.Logger;
import coil.boot.Application;
import coil.boot.CoilApplication;
import coil.security.Encryptors;
import coil.security.KEM;
import coil.security.KeyFactory;
import coil.security.KeyPair;
import coil.security.KeyPairGenerator;
import coil.security.NamedParameterSpec;
import coil.security.PKCS8EncodedKeySpec;
import coil.security.PrivateKey;
import coil.security.PublicKey;
import coil.security.SecretKey;
import coil.security.Signature;
import coil.security.TextEncryptor;
import coil.security.X509EncodedKeySpec;
import coil.security.jwt.JwsHeader;
import coil.security.jwt.Jwt;
import coil.security.jwt.JwtClaimsSet;
import coil.security.jwt.JwtDecoder;
import coil.security.jwt.JwtEncoder;
import coil.security.jwt.JwtEncoderParameters;
import coil.security.jwt.MacAlgorithm;
import coil.security.jwt.NimbusJwtDecoder;
import coil.security.jwt.NimbusJwtEncoder;
import coil.security.jwt.SignatureAlgorithm;
import coil.util.List;

@Logger
@Application
public class Main {
    static void fails(String what, Runnable r) {
        try {
            r.run();
            log.info("{}: no exception", what);
        } catch (RuntimeException e) {
            log.info("{}: {}", what, e);
        }
    }

    static void main() {
        signatures();
        encapsulation();
        openssl();
        tokens();
        errors();
    }

    static void signatures() {
        log.info("-- signatures");
        for (String name : List.of("ML-DSA-44", "ML-DSA-65", "ML-DSA-87", "ml-dsa")) {
            KeyPairGenerator generator = KeyPairGenerator.getInstance(name);
            KeyPair pair = generator.generateKeyPair();
            Signature signer = Signature.getInstance("ML-DSA");
            signer.initSign(pair.getPrivate());
            signer.update("pay ");
            signer.update("5 euros");
            String signature = signer.sign();
            Signature verifier = Signature.getInstance(pair.getPublic().getParams().getName());
            verifier.initVerify(pair.getPublic());
            verifier.update("pay 5 euros");
            Boolean good = verifier.verify(signature);
            verifier.update("pay 9 euros");
            Boolean changed = verifier.verify(signature);
            verifier.update("pay 5 euros");
            Boolean garbage = verifier.verify("not base64!");
            log.info("{} {} {}: {} characters, {} {} {}", generator.getAlgorithm(), pair.getPublic().getAlgorithm(),
                pair.getPrivate().getParams(), signature.length(), good, changed, garbage);
            KeyFactory factory = KeyFactory.getInstance("ML-DSA");
            PublicKey again = factory.generatePublic(new X509EncodedKeySpec(pair.getPublic().getEncoded()));
            PrivateKey secret = factory.generatePrivate(new PKCS8EncodedKeySpec(pair.getPrivate().getEncoded()));
            log.info("same keys: {} {}", again.equals(pair.getPublic()), secret.equals(pair.getPrivate()));
        }
        KeyPairGenerator generator = KeyPairGenerator.getInstance("ML-DSA");
        generator.initialize(NamedParameterSpec.ML_DSA_44);
        KeyPair pair = generator.generateKeyPair();
        log.info("{} {} {}", pair, pair.getPublic().getFormat(), pair.getPrivate().getFormat());
    }

    static void encapsulation() {
        log.info("-- encapsulation");
        for (String name : List.of("ML-KEM-512", "ML-KEM-768", "ML-KEM-1024", "ML-KEM")) {
            KeyPair receiver = KeyPairGenerator.getInstance(name).generateKeyPair();
            KEM.Encapsulated sent = KEM.getInstance("ML-KEM").newEncapsulator(receiver.getPublic()).encapsulate();
            SecretKey secret = KEM.getInstance(name).newDecapsulator(receiver.getPrivate()).decapsulate(sent.encapsulation());
            log.info("{} {}: {} characters, {} {}", name, receiver.getPublic().getParams(), sent.encapsulation().length(),
                secret.equals(sent.key()), secret);
            TextEncryptor mine = Encryptors.delux(sent.key().getEncoded(), "5c0744940b5c369b");
            TextEncryptor theirs = Encryptors.delux(secret.getEncoded(), "5c0744940b5c369b");
            log.info("{}", theirs.decrypt(mine.encrypt("hello")));
        }
    }

    static void openssl() {
        log.info("-- OpenSSL");
        KeyFactory dsa = KeyFactory.getInstance("ML-DSA");
        PublicKey pub = dsa.generatePublic(new X509EncodedKeySpec(OpenSsl.DSA_PUBLIC_PEM));
        PrivateKey priv = dsa.generatePrivate(new PKCS8EncodedKeySpec(OpenSsl.DSA_SEED));
        Signature s = Signature.getInstance("ML-DSA-44");
        s.initVerify(pub);
        s.update(OpenSsl.TEXT);
        log.info("its signature: {}", s.verify(OpenSsl.SIGNATURE));
        s.initSign(priv);
        s.update("mine");
        String mine = s.sign();
        s.initVerify(pub);
        s.update("mine");
        log.info("its key: {}", s.verify(mine));

        KeyFactory kem = KeyFactory.getInstance("ML-KEM-512");
        PrivateKey seed = kem.generatePrivate(new PKCS8EncodedKeySpec(OpenSsl.KEM_SEED));
        PrivateKey expanded = kem.generatePrivate(new PKCS8EncodedKeySpec(OpenSsl.KEM_PRIVATE_ONLY));
        KEM k = KEM.getInstance("ML-KEM");
        log.info("its secret: {} {} {}", seed.equals(expanded),
            OpenSsl.SECRET.equals(k.newDecapsulator(seed).decapsulate(OpenSsl.ENCAPSULATION).getEncoded()),
            OpenSsl.SECRET.equals(k.newDecapsulator(expanded).decapsulate(OpenSsl.ENCAPSULATION).getEncoded()));
        PublicKey to = kem.generatePublic(new X509EncodedKeySpec(OpenSsl.KEM_PUBLIC));
        KEM.Encapsulated e = k.newEncapsulator(to).encapsulate();
        log.info("its KEM key: {}", k.newDecapsulator(seed).decapsulate(e.encapsulation()).equals(e.key()));
    }

    static void tokens() {
        log.info("-- tokens");
        KeyPair pair = KeyPairGenerator.getInstance("ML-DSA-65").generateKeyPair();
        JwtEncoder encoder = NimbusJwtEncoder.withKeyPair(pair.getPublic(), pair.getPrivate()).build();
        JwtDecoder decoder = NimbusJwtDecoder.withPublicKey(pair.getPublic())
            .signatureAlgorithm(SignatureAlgorithm.ML_DSA_65).build();
        JwtClaimsSet claims = JwtClaimsSet.builder().subject("ann").claim("scope", "orders").build();
        Jwt jwt = decoder.decode(encoder.encode(JwtEncoderParameters.from(claims)).getTokenValue());
        log.info("{} {} {}", jwt.getSubject(), jwt.getHeaders(), jwt.getClaims());
        JwsHeader header = JwsHeader.with(SignatureAlgorithm.ML_DSA_65).keyId("k1").build();
        log.info("{}", decoder.decode(encoder.encode(JwtEncoderParameters.from(header, claims)).getTokenValue()).getHeaders());

        String token = encoder.encode(JwtEncoderParameters.from(claims)).getTokenValue();
        KeyPair other = KeyPairGenerator.getInstance("ML-DSA-65").generateKeyPair();
        fails("another key", () -> NimbusJwtDecoder.withPublicKey(other.getPublic()).build().decode(token));
        fails("HMAC with the public key", () -> {
            JwtEncoder mac = NimbusJwtEncoder.withSecretKey(pair.getPublic().getEncoded()).build();
            decoder.decode(mac.encode(JwtEncoderParameters.from(claims)).getTokenValue());
        });
        fails("HS256 header", () -> encoder.encode(
            JwtEncoderParameters.from(JwsHeader.with(MacAlgorithm.HS256).build(), claims)));
        fails("not a pair", () -> NimbusJwtEncoder.withKeyPair(other.getPublic(), pair.getPrivate()).build());
        fails("wrong algorithm", () -> NimbusJwtDecoder.withPublicKey(pair.getPublic())
            .signatureAlgorithm(SignatureAlgorithm.ML_DSA_44).build());
        KeyPair kem = KeyPairGenerator.getInstance("ML-KEM").generateKeyPair();
        fails("KEM key", () -> NimbusJwtDecoder.withPublicKey(kem.getPublic()).build());
    }

    static void errors() {
        log.info("-- errors");
        KeyPair dsa = KeyPairGenerator.getInstance("ML-DSA-44").generateKeyPair();
        KeyPair kem = KeyPairGenerator.getInstance("ML-KEM-512").generateKeyPair();
        fails("generator", () -> KeyPairGenerator.getInstance("DSA"));
        fails("signature", () -> Signature.getInstance("ML-KEM"));
        fails("kem", () -> KEM.getInstance("ML-DSA"));
        fails("parameters", () -> KeyPairGenerator.getInstance("ML-DSA").initialize(NamedParameterSpec.ML_KEM_512));
        fails("not initialized", () -> Signature.getInstance("ML-DSA").sign());
        fails("KEM key signs", () -> Signature.getInstance("ML-DSA").initSign(kem.getPrivate()));
        fails("other set", () -> Signature.getInstance("ML-DSA-65").initVerify(dsa.getPublic()));
        fails("null key", () -> KEM.getInstance("ML-KEM").newEncapsulator(null));
        fails("short", () -> KEM.getInstance("ML-KEM").newDecapsulator(kem.getPrivate()).decapsulate("AAAA"));
        fails("not Base64", () -> new X509EncodedKeySpec("?"));
        fails("not DER", () -> KeyFactory.getInstance("ML-DSA").generatePublic(new X509EncodedKeySpec("AAAA")));
        fails("public as private", () -> KeyFactory.getInstance("ML-DSA")
            .generatePrivate(new PKCS8EncodedKeySpec(dsa.getPublic().getEncoded())));
        fails("other family", () -> KeyFactory.getInstance("ML-DSA")
            .generatePublic(new X509EncodedKeySpec(kem.getPublic().getEncoded())));
        try {
            KeyFactory.getInstance("DSA");
        } catch (NoSuchAlgorithmException e) {
            log.info("caught {}", e.getMessage());
        }
    }
}
