entry s.Main;

import coil.Logger;
import coil.security.Base64;
import coil.security.BCryptPasswordEncoder;
import coil.security.DigestUtils;
import coil.security.Hex;
import coil.security.HmacUtils;
import coil.security.Pbkdf2PasswordEncoder;
import coil.security.SecureRandom;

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

    static void main() {
        // FIPS 180, RFC 1321
        log.info(DigestUtils.md5Hex("abc"));
        log.info(DigestUtils.sha1Hex("abc"));
        log.info(DigestUtils.sha224Hex("abc"));
        log.info(DigestUtils.sha256Hex("abc"));
        log.info(DigestUtils.sha384Hex("abc"));
        log.info(DigestUtils.sha512Hex("abc"));
        log.info(DigestUtils.sha256Hex("héllo 🙂"));
        log.info("{} {} {}", DigestUtils.isEqual("abc", "abc"), DigestUtils.isEqual("abc", "abd"), DigestUtils.isEqual("abc", null));

        // RFC 4231, test case 2
        log.info(HmacUtils.hmacSha256Hex("Jefe", "what do ya want for nothing?"));
        log.info(HmacUtils.hmacSha384Hex("Jefe", "what do ya want for nothing?"));
        log.info(HmacUtils.hmacSha512Hex("Jefe", "what do ya want for nothing?"));
        log.info(HmacUtils.hmacMd5Hex("Jefe", "what do ya want for nothing?"));
        log.info(HmacUtils.hmacSha1Hex("Jefe", "what do ya want for nothing?"));
        log.info(HmacUtils.hmacSha256Base64("Jefe", "what do ya want for nothing?"));

        log.info("{} {} {}", Base64.encode("hi"), Base64.encode("a?b>c~~"), Base64.encodeUrlSafe("a?b>c~~"));
        log.info("{} {} [{}]", Base64.decode("aGk="), Base64.decodeUrlSafe("YT9iPmN-fg"), Base64.decode(""));
        log.info("{} {}", Hex.encode("Coil"), Hex.decode("436F696c"));

        // The bcrypt hashes are jBCrypt's and crypt_blowfish's test vectors.
        BCryptPasswordEncoder bcrypt = new BCryptPasswordEncoder(4);
        log.info("{}", bcrypt.matches("", "$2a$06$DCq7YPn5Rq63x1Lad4cll.TV4S6ytwfsfvkgY8jIucDrjc8deX1s."));
        log.info("{}", bcrypt.matches("a", "$2a$06$m0CrhHm10qJ3lXRY.5zDGO3rS2KdeeWLuGmsfGlMfOxih58VYVfxe"));
        log.info("{}", bcrypt.matches("abc", "$2a$06$If6bvum7DFjUnE9p2uDeDu0YHzrHM6tf.iqN8.yx.jNN1ILEf7h0i"));
        log.info("{}", bcrypt.matches("U*U", "$2a$05$CCCCCCCCCCCCCCCCCCCCC.E5YPO9kmyuRGyh0XouQYb4YMJKvyOeW"));
        log.info("{}", bcrypt.matches("U*V", "$2a$05$CCCCCCCCCCCCCCCCCCCCC.E5YPO9kmyuRGyh0XouQYb4YMJKvyOeW"));
        String hash = bcrypt.encode("s3cret");
        log.info("{} {} {}", hash.length(), hash.substring(0, 7), bcrypt.matches("s3cret", hash));
        log.info("{} {}", bcrypt.matches("S3cret", hash), hash.equals(bcrypt.encode("s3cret")));
        log.info("{} {}", bcrypt.upgradeEncoding(hash), new BCryptPasswordEncoder().upgradeEncoding(hash));
        log.info("{}", bcrypt.matches("x", "plain"));

        Pbkdf2PasswordEncoder pbkdf2 = new Pbkdf2PasswordEncoder("pepper", 16, 1000);
        String stored = pbkdf2.encode("s3cret");
        log.info("{} {} {}", stored.length(), pbkdf2.matches("s3cret", stored), pbkdf2.matches("other", stored));
        log.info("{}", new Pbkdf2PasswordEncoder("", 16, 1000).matches("s3cret", stored));

        // Made with Python's hashlib.pbkdf2_hmac
        log.info("{}", pbkdf2.matches("s3cret",
            "000102030405060708090a0b0c0d0e0fa005700013e65011bbe4fa9956da9965f3f6ac3c7292e5426ba878408498ff92"));

        Int n = SecureRandom.nextInt(6);
        log.info("{} {} {}", n >= 0 && n < 6, SecureRandom.nextHex(16).length(), SecureRandom.nextToken(32).length());
        log.info("{}", SecureRandom.nextToken(16).equals(SecureRandom.nextToken(16)));

        fails("long password", () -> bcrypt.encode("x".repeat(73)));
        fails("strength", () -> new BCryptPasswordEncoder(3));
        fails("null password", () -> bcrypt.matches(null, hash));
        fails("base64", () -> Base64.decode("a*bc"));
        fails("base64 length", () -> Base64.decode("abcde"));
        fails("base64 bytes", () -> Base64.decode("/w=="));
        fails("hex", () -> Hex.decode("abc"));
        fails("key", () -> HmacUtils.hmacSha256Hex("", "x"));
        fails("bound", () -> SecureRandom.nextInt(0));
    }
}
