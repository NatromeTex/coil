entry p.Main;

import coil.Logger;
import coil.security.Argon2PasswordEncoder;
import coil.security.BCryptPasswordEncoder;
import coil.security.DelegatingPasswordEncoder;
import coil.security.DigestUtils;
import coil.security.Encryptors;
import coil.security.KeyGenerators;
import coil.security.NoOpPasswordEncoder;
import coil.security.PasswordEncoder;
import coil.security.PasswordEncoderFactories;
import coil.security.Pbkdf2PasswordEncoder;
import coil.security.SCryptPasswordEncoder;
import coil.security.TextEncryptor;
import coil.util.Map;

// A project class can be a PasswordEncoder too.
class Reversed implements PasswordEncoder {
    public String encode(String raw) {
        String out = "";
        for (Int i = raw.length() - 1; i >= 0; i--) out += raw.charAt(i);
        return out;
    }
    public Boolean matches(String raw, String encoded) { return encode(raw).equals(encoded); }
}

@Logger
public class Main {
    static void fails(String what, Runnable r) {
        try {
            r.run();
            log.info("{}: no exception", what);
        } catch (RuntimeException e) {
            log.info("{}: {}", what, e);
        }
    }

    static void check(String name, PasswordEncoder encoder) {
        String stored = encoder.encode("s3cret");
        log.info("{}: {} {} {}", name, encoder.matches("s3cret", stored), encoder.matches("other", stored),
            stored.equals(encoder.encode("s3cret")));
    }

    static void main() {
        // FIPS 202; the long text spans two blocks of SHA3-256
        log.info(DigestUtils.sha3_224Hex("abc"));
        log.info(DigestUtils.sha3_256Hex("abc"));
        log.info(DigestUtils.sha3_384Hex("abc"));
        log.info(DigestUtils.sha3_512Hex("abc"));
        log.info(DigestUtils.sha3_256Hex("Coil ".repeat(60)));
        log.info(DigestUtils.sha3_512Hex(""));

        // Every encoder through the interface, and a project class
        check("bcrypt", new BCryptPasswordEncoder(4));
        check("pbkdf2", new Pbkdf2PasswordEncoder("pepper", 16, 1000));
        check("scrypt", new SCryptPasswordEncoder(1024, 8, 1, 32, 16));
        check("argon2", new Argon2PasswordEncoder(16, 32, 1, 64, 1));
        check("noop", NoOpPasswordEncoder.getInstance());
        check("reversed", new Reversed());

        // scrypt: RFC 7914's vector in Spring Security's format, and Python's hashlib
        SCryptPasswordEncoder scrypt = SCryptPasswordEncoder.defaultsForSpringSecurity_v4_1();
        log.info("{}", scrypt.matches("password",
            "$a0810$TmFDbA==$/bq+HJ00cgB4VucZDQHp/nxq18vII3gw53N2Y0s3MWIurzDZLiKjiG/xCSedmDDaxyevuUqD7m2DYMvfoswGQA=="));
        String v41 = "$e0801$AAECAwQFBgcICQoLDA0ODw==$sQt2Crs2dAAI+hZ3J/UFLcVWnMr/iKmU3PIVM7cvy3Y=";
        log.info("{} {}", scrypt.matches("s3cret", v41), scrypt.matches("S3cret", v41));
        log.info("{} {}", scrypt.upgradeEncoding(v41), SCryptPasswordEncoder.defaultsForSpringSecurity_v5_8().upgradeEncoding(v41));
        log.info("{}", scrypt.matches("s3cret", "$e0801$broken"));

        // argon2: the reference implementation's test vectors
        Argon2PasswordEncoder argon2 = Argon2PasswordEncoder.defaultsForSpringSecurity_v5_8();
        log.info("{}", argon2.matches("password",
            "$argon2id$v=19$m=65536,t=2,p=1$c29tZXNhbHQ$CTFhFdXPJO1aFaMaO6Mm5c8y7cJHAph8ArZWb2GRPPc"));
        log.info("{}", argon2.matches("password",
            "$argon2i$v=19$m=65536,t=2,p=1$c29tZXNhbHQ$wWKIMhR9lyDFvRz9YTZweHKfbftvj+qf+YFY4NeBbtA"));
        log.info("{}", argon2.matches("password",
            "$argon2i$m=65536,t=2,p=1$c29tZXNhbHQ$9sTbSlTio3Biev89thdrlKKiCaYsjjYVJxGAL3swxpQ"));
        log.info("{}", argon2.matches("password",
            "$argon2i$v=19$m=65536,t=2,p=4$c29tZXNhbHQ$RdescudvJCsgt3ub+b+dWRWJTmaaJObG"));
        log.info("{}", argon2.matches("Password",
            "$argon2i$v=19$m=65536,t=2,p=4$c29tZXNhbHQ$RdescudvJCsgt3ub+b+dWRWJTmaaJObG"));
        String a = argon2.encode("s3cret");
        log.info("{} {}", a.substring(0, 31), argon2.upgradeEncoding(a));
        log.info("{}", Argon2PasswordEncoder.defaultsForSpringSecurity_v5_2().upgradeEncoding(a));
        log.info("{}", argon2.matches("s3cret", "$argon2id$v=19$m=oops"));

        // pbkdf2 with Spring Security 5.5's defaults (HMAC-SHA-1), from Python's hashlib
        Pbkdf2PasswordEncoder old = Pbkdf2PasswordEncoder.defaultsForSpringSecurity_v5_5();
        log.info("{}", old.matches("s3cret", "00010203040506076aeb95b366adc534210a7908ae30ac94f3b96dfc1092315bf68880bb86e65aac"));

        // Spring Security's default: {id} names the encoder
        PasswordEncoder delegating = PasswordEncoderFactories.createDelegatingPasswordEncoder();
        String stored = delegating.encode("s3cret");
        log.info("{} {} {}", stored.substring(0, 12), delegating.matches("s3cret", stored), delegating.upgradeEncoding(stored));
        log.info("{} {}", delegating.matches("s3cret", "{noop}s3cret"), delegating.upgradeEncoding("{noop}s3cret"));
        log.info("{}", delegating.matches("password",
            "{scrypt}$a0810$TmFDbA==$/bq+HJ00cgB4VucZDQHp/nxq18vII3gw53N2Y0s3MWIurzDZLiKjiG/xCSedmDDaxyevuUqD7m2DYMvfoswGQA=="));
        log.info("{}", delegating.matches("s3cret",
            "{pbkdf2}00010203040506076aeb95b366adc534210a7908ae30ac94f3b96dfc1092315bf68880bb86e65aac"));
        fails("unknown id", () -> delegating.matches("s3cret", "{md5}abc"));
        fails("no id", () -> delegating.matches("s3cret", "s3cret"));

        Map<String, PasswordEncoder> encoders = new Map<String, PasswordEncoder>();
        encoders.put("rev", new Reversed());
        encoders.put("noop", NoOpPasswordEncoder.getInstance());
        DelegatingPasswordEncoder mine = new DelegatingPasswordEncoder("rev", encoders);
        mine.setDefaultPasswordEncoderForMatches(NoOpPasswordEncoder.getInstance());
        log.info("{} {} {}", mine.encode("abc"), mine.matches("abc", "{rev}cba"), mine.matches("plain", "plain"));
        fails("missing id", () -> new DelegatingPasswordEncoder("bcrypt", encoders));

        // Encryption: AES-256-GCM (delux) and AES-256-CBC (text)
        String salt = KeyGenerators.string().generateKey();
        log.info("{}", salt.length());
        TextEncryptor gcm = Encryptors.delux("password", salt);
        TextEncryptor cbc = Encryptors.text("password", salt);
        String[] texts = {"", "hello", "exactly 16 bytes", "héllo 🙂 ".repeat(10)};
        for (String text : texts) {
            String g = gcm.encrypt(text);
            String c = cbc.encrypt(text);
            log.info("{} {} {} {}", gcm.decrypt(g).equals(text), cbc.decrypt(c).equals(text), g.length(), c.length());
        }
        log.info("{}", gcm.encrypt("hello").equals(gcm.encrypt("hello")));
        log.info("{}", Encryptors.delux("password", salt).decrypt(gcm.encrypt("again")));
        String sealed = gcm.encrypt("hello");
        String changed = sealed.substring(0, sealed.length() - 1) + (sealed.endsWith("0") ? "1" : "0");
        fails("changed", () -> gcm.decrypt(changed));
        fails("wrong password", () -> Encryptors.delux("other", salt).decrypt(sealed));
        fails("wrong password cbc", () -> Encryptors.text("other", salt).decrypt(cbc.encrypt("hello")));
        fails("short", () -> gcm.decrypt("abcd"));
        fails("salt", () -> Encryptors.delux("password", "xyz"));
        log.info("{}", Encryptors.noOpText().encrypt("same"));

        fails("scrypt cost", () -> new SCryptPasswordEncoder(1000, 8, 1, 32, 16));
        fails("argon2 memory", () -> new Argon2PasswordEncoder(16, 32, 2, 8, 1));
    }
}
