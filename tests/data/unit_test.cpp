// Unit tests that need no database server: hashing vectors, SCRAM, base64, URL
// parsing, placeholder scanning, value conversions, the connection pool's
// limit and cron expressions.
#include <coil/boot/boot.hpp>
#include <coil/data/data.hpp>
#include <coil/data/session.hpp>
#include <coil/security/pqc.hpp>
#include <coil/validation/regex.h>

#include <cstdio>

using namespace coil::data;
namespace c = coil::data::crypto;

static int checks = 0, failures = 0;
#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        ++checks;                                                                                                      \
        if (!(cond)) {                                                                                                 \
            ++failures;                                                                                                \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                                                \
        }                                                                                                              \
    } while (0)
#define CHECK_EQ(a, b)                                                                                                 \
    do {                                                                                                               \
        ++checks;                                                                                                      \
        auto va = (a);                                                                                                 \
        auto vb = (b);                                                                                                 \
        if (!(va == vb)) {                                                                                             \
            ++failures;                                                                                                \
            std::printf("FAIL %s:%d: %s == %s\n", __FILE__, __LINE__, #a, #b);                                         \
        }                                                                                                              \
    } while (0)

template <class F>
static std::string throws(F f) {
    try {
        f();
    } catch (const SQLException &e) {
        return e.getSQLState() + " " + e.getMessage();
    }
    return "(no exception)";
}

// The first time after `from` ("2026-12-15 10:00:00") that the expression matches.
static std::string next(const char *cron, const char *from) {
    coil_cron c;
    char why[256];
    if (!coil_cron_parse(cron, &c, why, sizeof why)) return why;
    std::tm t{};
    std::sscanf(from, "%d-%d-%d %d:%d:%d", &t.tm_year, &t.tm_mon, &t.tm_mday, &t.tm_hour, &t.tm_min, &t.tm_sec);
    t.tm_year -= 1900;
    t.tm_mon--;
    t.tm_isdst = -1;
    std::time_t at = 0;
    if (!coil::boot::detail::cron_next(c, std::mktime(&t), at)) return "never";
    coil::rt::local_time(at, t);
    char out[32];
    std::strftime(out, sizeof out, "%Y-%m-%d %H:%M:%S", &t);
    return out;
}

int main() {
    // Hash vectors (RFC 1321, FIPS 180, RFC 4231, RFC 7914).
    CHECK_EQ(c::hex(c::md5("")), std::string("d41d8cd98f00b204e9800998ecf8427e"));
    CHECK_EQ(c::hex(c::md5("abc")), std::string("900150983cd24fb0d6963f7d28e17f72"));
    CHECK_EQ(c::hex(c::sha1("abc")), std::string("a9993e364706816aba3e25717850c26c9cd0d89d"));
    CHECK_EQ(c::hex(c::sha1(std::string(1000000, 'a'))), std::string("34aa973cd4c4daa4f61eeb2bdbad27316534016f"));
    CHECK_EQ(c::hex(c::sha256("abc")),
             std::string("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
    CHECK_EQ(c::hex(c::sha256("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq")),
             std::string("248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"));
    CHECK_EQ(c::hex(c::hmac_sha256(std::string(20, '\x0b'), "Hi There")),
             std::string("b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7"));
    CHECK_EQ(c::hex(c::hmac_sha256(std::string(131, '\xaa'), "Test Using Larger Than Block-Size Key - Hash Key First")),
             std::string("60e431591ee0b67f0d8a26aacbf5b77f8e0bc6213728c5140546040f0ee37f54"));
    CHECK_EQ(c::hex(c::pbkdf2_sha256("passwd", "salt", 1)).substr(0, 64),
             std::string("55ac046e56e3089fec1691c22544b605f94185216dde0465e68b9d57c20dacbc"));
    CHECK_EQ(c::hex(c::pbkdf2_sha256("password", "salt", 4096)),
             std::string("c5e478d59288c841aa530db6845c4c8d962893a001ce4e11a4963873aa98134a"));

    // base64 round trips.
    CHECK_EQ(c::base64(""), std::string(""));
    CHECK_EQ(c::base64("f"), std::string("Zg=="));
    CHECK_EQ(c::base64("fo"), std::string("Zm8="));
    CHECK_EQ(c::base64("foo"), std::string("Zm9v"));
    CHECK_EQ(c::unbase64("Zm9vYmFy"), std::string("foobar"));
    CHECK_EQ(c::unbase64("Zm9v\nYmE="), std::string("fooba"));

    // SCRAM-SHA-256 example from RFC 7677 section 3.
    {
        std::string client_first_bare = "n=user,r=rOprNGfwEbeRWgbNEkqO";
        std::string server_first = "r=rOprNGfwEbeRWgbNEkqO%hvYDpWUa2RaTCAfuxFIlj)hNlF$k0,s=W22ZaJ0SNY7soEsUEjb6gQ==,i=4096";
        std::string final_no_proof = "c=biws,r=rOprNGfwEbeRWgbNEkqO%hvYDpWUa2RaTCAfuxFIlj)hNlF$k0";
        std::string auth = client_first_bare + "," + server_first + "," + final_no_proof;
        c::Bytes salted = c::pbkdf2_sha256("pencil", c::unbase64("W22ZaJ0SNY7soEsUEjb6gQ=="), 4096);
        c::Bytes client_key = c::hmac_sha256(salted, "Client Key");
        c::Bytes proof = c::xor_bytes(client_key, c::hmac_sha256(c::sha256(client_key), auth));
        CHECK_EQ(c::base64(proof), std::string("dHzbZapWIk4jUhN+Ute9ytag9zjfMHgsqmmiz7AndVQ="));
        c::Bytes server_sig = c::hmac_sha256(c::hmac_sha256(salted, "Server Key"), auth);
        CHECK_EQ(c::base64(server_sig), std::string("6rriTRBi23WpRR/wtup+mMhUZUn/dB5nLTJRsjl95G4="));
    }

    // URLs.
    {
        DataSourceUrl u = parse_url("jdbc:postgresql://db.example:6543/app?user=bob&password=p%40ss&sslmode=disable");
        CHECK_EQ(u.scheme, std::string("postgresql"));
        CHECK_EQ(u.host, std::string("db.example"));
        CHECK_EQ(u.port, 6543);
        CHECK_EQ(u.database, std::string("app"));
        CHECK_EQ(u.prop("user"), std::string("bob"));
        CHECK_EQ(u.prop("password"), std::string("p@ss"));
        u = parse_url("jdbc:mysql://[::1]/shop");
        CHECK_EQ(u.host, std::string("::1"));
        CHECK_EQ(u.port, 3306);
        CHECK_EQ(u.database, std::string("shop"));
        u = parse_url("postgresql://localhost");
        CHECK_EQ(u.port, 5432);
        CHECK_EQ(u.database, std::string(""));
        u = parse_url("postgres://bob:p%40+s@db.example/app");
        CHECK_EQ(u.scheme + " " + u.host + " " + u.database, std::string("postgresql db.example app"));
        CHECK_EQ(u.prop("user") + " " + u.prop("password"), std::string("bob p@+s"));
        u = parse_url("jdbc:sqlite::memory:");
        CHECK_EQ(u.database, std::string(":memory:"));
        u = parse_url("jdbc:sqlite:data/app.db");
        CHECK_EQ(u.database, std::string("data/app.db"));
        CHECK_EQ(throws([] { parse_url("jdbc:oracle:thin:@x"); }),
                 std::string("08001 No suitable driver found for jdbc:oracle:thin:@x"));
        CHECK_EQ(throws([] { parse_url("jdbc:mysql://h:99999/x"); }),
                 std::string("08001 Malformed URL: jdbc:mysql://h:99999/x (bad port '99999')"));
    }

    // Placeholders.
    {
        auto n = [](const char *sql, bool bs, bool dq) { return find_placeholders(sql, bs, dq).size(); };
        CHECK_EQ(n("SELECT * FROM t WHERE a = ? AND b = ?", false, false), std::size_t(2));
        CHECK_EQ(n("SELECT '?', \"?\", `?` FROM t WHERE a = ?", false, false), std::size_t(1));
        CHECK_EQ(n("SELECT 'it''s ?' -- ?\n, ? /* ? */", false, false), std::size_t(1));
        CHECK_EQ(n("SELECT 'a\\'?' , ?", true, false), std::size_t(1)); // MySQL backslash escape
        CHECK_EQ(n("SELECT 'a\\', ?", false, false), std::size_t(1)); // standard SQL: \ is literal
        CHECK_EQ(n("SELECT 'a\\', ?", true, false), std::size_t(0));  // MySQL: the string is still open
        CHECK_EQ(n("SELECT $$ ? $$, $tag$ ? $tag$, ?", false, true), std::size_t(1));
        CHECK_EQ(n("SELECT a$1, ?", false, true), std::size_t(1));
        CHECK_EQ(n("# ?\nSELECT ?", true, false), std::size_t(1));
    }

    // Value conversions.
    {
        CHECK_EQ(SqlValue::of_text(" 42").as_int(), std::int64_t(42));
        CHECK_EQ(SqlValue::of_text("2.5").as_double(), 2.5);
        CHECK_EQ(SqlValue::of_text("t").as_bool(), true);
        CHECK_EQ(SqlValue::of_text("off").as_bool(), false);
        CHECK_EQ(SqlValue::of_int(7).as_text(), std::string("7"));
        CHECK_EQ(SqlValue::of_bool(true).as_text(), std::string("true"));
        CHECK_EQ(throws([] { SqlValue::of_text("abc").as_int(); }),
                 std::string("22018 Cannot convert value 'abc' to an integer"));
    }

    // Cron expressions. 2026-12-15 is a Tuesday.
    {
        const char *now = "2026-12-15 10:00:14";
        auto is = [](const char *s) { return std::string(s); };
        CHECK_EQ(next("*/15 * * * * *", now), is("2026-12-15 10:00:15"));
        CHECK_EQ(next("14 0 10 * * *", now), is("2026-12-16 10:00:14")); // after now, not at it
        CHECK_EQ(next("0 30 10-12/2 * * SUN", now), is("2026-12-20 10:30:00"));
        CHECK_EQ(next("0 0 3 * * MON-FRI", "2026-12-18 03:00:00"), is("2026-12-21 03:00:00"));
        CHECK_EQ(next("0 0 0 * * 0,7", now), is("2026-12-20 00:00:00"));
        CHECK_EQ(next("0 0 0 L * *", "2027-02-10 00:00:00"), is("2027-02-28 00:00:00"));
        CHECK_EQ(next("0 0 12 * * MON#2", now), is("2027-01-11 12:00:00"));
        CHECK_EQ(next("0 0 0 * * 5L", now), is("2026-12-25 00:00:00"));
        CHECK_EQ(next("0 0 0 15W * *", "2027-05-01 00:00:00"), is("2027-05-14 00:00:00"));
        CHECK_EQ(next("0 0 0 29 FEB *", now), is("2028-02-29 00:00:00"));
        CHECK_EQ(next("0 0 0 30 2 *", now), is("never"));
        CHECK_EQ(next("@monthly", now), is("2027-01-01 00:00:00"));
        CHECK_EQ(next("0 0 24 * * *", now), is("'24' is not valid for the hour in cron expression \"0 0 24 * * *\""));
    }

    // The pool: a thread without a place waits, and gives up in time.
    {
        PoolSettings settings;
        settings.connection_timeout = std::chrono::milliseconds(50);
        Database db([] { return DriverManager::getConnection("jdbc:sqlite::memory:"); }, [](const std::string &) {}, settings);
        db.run("create table t (n integer)");
        std::string error;
        auto insert = [&] {
            try {
                db.run("insert into t values (1)");
                error = "";
            } catch (const coil::Panic &e) {
                error = e.what();
            }
        };
        {
            Transaction tx(db);
            insert(); // this thread has the connection
            CHECK_EQ(error, std::string());
            std::thread(insert).join();
            CHECK_EQ(error, std::string("DataAccessResourceFailureException: Unable to acquire JDBC Connection [BurnBabyBurn - "
                                        "Connection is not available, request timed out after 50ms (active=1, waiting=0)]"));
        } // rolled back
        std::thread(insert).join();
        CHECK_EQ(error, std::string());
        CHECK_EQ(db.run("select n from t").rows.size(), std::size_t(1));
        db.close();
        insert();
        CHECK_EQ(error, std::string("IllegalStateException: The application's database connection has been closed"));
    }

    // ML-KEM and ML-DSA: seeds from NIST's ACVP vectors, with SHA-256 of the expected keys.
    {
        using namespace coil::security::crypto;
        auto bytes = [](const char *hex_digits) {
            Bytes b;
            unhex(hex_digits, b);
            return b;
        };
        auto digest = [](const Bytes &a, const Bytes &b) { return hex(sha256(a + b)); };
        const struct {
            int set;
            const char *d, *z, *keys, *sealed;
        } kems[] = {
            {512, "65C47C5081A788044013AEBD3F969BB255F31333E028C5EA76AEB049BA086A67",
             "F79E9F443EA5C7A8E687AB79CF36AC521F40B777BB09730508BAF649506E8CEC",
             "60cf5d4dfd4d7bc9e6002f4d07ba92039a9490114099514494ee421322658e59", "86123996a22b2653c056a3a081eccf1d77587b882cf477fd37c8261e27a5b0d5"},
            {768, "662F991D44C84D2580DD89393968EC2DDD33B905195C3596EC5293CD714F78CB",
             "C843F5583D31B7593C28859DA3A127764D124352B6A7CC5B87D74FFC22894E05",
             "a0003cea7e8280e6e7624227f6a91545504f46f838324e675d2f5ee3690fe0ba", "44a568eb54dbf7afd575bc65e398c5c6a51fcb943d694c54b39a47d9e2f0c8fd"},
            {1024, "7C8871D318C2C067887104C7E51C86D10F91CE1EBBFDC1C05584468E878D1114",
             "EF0634E59C78932B723A17FD4053A08B61CEAA9ABEF3B2B16E0D4BABEE33A2A0",
             "f36d67922b3ded480a7600af714865b3ca65098dacca06a3a33757bc8027e0e6", "bd0cbd7014e1a4b6a9211bae946929aca296dfd5a7b83dda636f1acec63855bb"},
        };
        for (const auto &t : kems) {
            MlKem kem(t.set);
            pqc::KeyPair k = kem.generate(bytes(t.d), bytes(t.z));
            CHECK_EQ(digest(k.public_key, k.private_key), std::string(t.keys));
            CHECK_EQ(kem.valid_public_key(k.public_key) && kem.valid_private_key(k.private_key), true);
            MlKem::Encapsulated e = kem.encapsulate(k.public_key, bytes(t.d));
            CHECK_EQ(digest(e.secret, e.ciphertext), std::string(t.sealed));
            CHECK_EQ(kem.decapsulate(k.private_key, e.ciphertext) == e.secret, true);
            e.ciphertext[9] ^= 1;
            CHECK_EQ(kem.decapsulate(k.private_key, e.ciphertext) == e.secret, false);
            k.public_key[0] = k.public_key[1] = '\xff'; // a coefficient above q
            CHECK_EQ(kem.valid_public_key(k.public_key), false);
        }
        const struct {
            int set;
            const char *seed, *keys, *signature;
        } signers[] = {
            {44, "0B12FA1C4D28BC2EE27D7973AE400991B26C7D97497B4F4EEF66D2D945BDD22B",
             "f7a7ab2eb6c5bc0c6c728eb4f73ecf978e3ded8ad94716a538f19c07db2d2229", "80fb6bf245a527f43f94fbd5d5362ed4b798c4cf919dc4d769eff6280b3427e0"},
            {65, "89FA68C4FB91EF4B99881FEEC9C101B9B58387D20AC49067FCD0948EE63ABDF7",
             "67bcba5890c06b5463c45e01268600874e7d50237fb85658ddf355c67e2545ab", "2c3db175c901ea30b1faf79e041727ac0a84c8feb858cb85b551c1657bef52f3"},
            {87, "8998D24AC3C5BC14F7A882DB264AD148BDA19CA0245B5FF3619C23886EAAE8E8",
             "a687a8aaba2a0aa374ea6eecc9049aea0e82fb986f6235e08c67424ceeacd2ce", "7ddc70a37eeba46521ce915a01a2335dfe3e708a1441e85d9fc4cd45e4aa3c28"},
        };
        for (const auto &t : signers) {
            MlDsa dsa(t.set);
            pqc::KeyPair k = dsa.generate(bytes(t.seed));
            CHECK_EQ(digest(k.public_key, k.private_key), std::string(t.keys));
            CHECK_EQ(digest(dsa.sign_internal(k.private_key, "abc", Bytes(32, '\0')), ""), std::string(t.signature));
            Bytes s = dsa.sign(k.private_key, "abc", "context");
            CHECK_EQ(dsa.verify(k.public_key, "abc", s, "context"), true);
            CHECK_EQ(dsa.verify(k.public_key, "abc", s), false);
            CHECK_EQ(dsa.verify(k.public_key, "abd", s, "context"), false);
            s[40] ^= 1;
            CHECK_EQ(dsa.verify(k.public_key, "abc", s, "context"), false);
        }
    }

    // Encoded keys: a damaged one is refused with an InvalidKeySpecException.
    {
        namespace sd = coil::security::detail;
        using coil::security::crypto::Bytes;
        for (const sd::KeyAlgorithm &alg : sd::key_algorithms) {
            sd::AlgorithmName any;
            sd::AlgorithmName::find(alg.family, any);
            const sd::KeyPairData pair = sd::generate(alg, 2048);
            const Bytes pub = pair.pub.encoded(), both = pair.priv.encoded();
            CHECK_EQ(sd::read_public_key(pub, any).key == pair.pub.key, true);
            CHECK_EQ(sd::read_private_key(both, any).key == pair.priv.key, true);
            if (alg.named) {
                const Bytes expanded = sd::PrivateKeyData{&alg, "", pair.priv.key}.encoded();
                CHECK_EQ(sd::read_private_key(expanded, any).seed, Bytes());
            }
            // 0: refused as it should be, 1: read, 2: something else went wrong
            auto outcome = [&](const Bytes &in, bool priv) {
                try {
                    if (priv) sd::read_private_key(in, any);
                    else sd::read_public_key(in, any);
                    return 1;
                } catch (const coil::Panic &e) {
                    return std::string(e.what()).rfind("InvalidKeySpecException: ", 0) == 0 ? 0 : 2;
                } catch (...) {
                    return 2;
                }
            };
            int bad = 0;
            for (std::size_t n = 0; n < 60; n++) {
                bad += outcome(pub.substr(0, n), false) != 0;
                bad += outcome(both.substr(0, n), true) != 0;
                Bytes x = pub, y = both;
                x[n] = static_cast<char>(x[n] ^ 0xff);
                y[n] = static_cast<char>(y[n] ^ 0xff);
                bad += outcome(x, false) == 2; // may still be some key
                bad += outcome(y, true) != 0;  // its parts no longer belong together
            }
            bad += outcome(pub + "x", false) != 0;
            bad += outcome(both + "x", true) != 0;
            bad += outcome(pub.substr(0, pub.size() - 1), false) != 0;
            CHECK_EQ(bad, 0);
        }
    }

    // ECDSA's nonces and signatures: RFC 6979, A.2.5 and A.2.7.
    {
        using namespace coil::security::crypto;
        auto sign = [](int bits, int hash, const char *key) {
            Bytes d;
            unhex(key, d);
            const Curve &c = Curve::of(bits);
            Bytes sig = c.sign(d, hash, "sample"), pub = c.public_of(d);
            CHECK_EQ(c.verify(pub, hash, "sample", sig), true);
            CHECK_EQ(c.verify(pub, hash, "Sample", sig), false);
            CHECK_EQ(c.verify(pub, hash, "sample", Bytes(sig.size(), '\0')), false);
            pub[9] ^= 1;
            CHECK_EQ(c.valid_public(pub), false);
            return hex(sig);
        };
        CHECK_EQ(sign(256, 256, "C9AFA9D845BA75166B5C215767B1D6934E50C3DB36E89B127B8A622B120F6721"),
                 std::string("efd48b2aacb6a8fd1140dd9cd45e81d69d2c877b56aaf991c34d0ea84eaf3716"
                             "f7cb1c942d657c41d436c7a1b6e29f65f3e900dbb9aff4064dc4ab2f843acda8"));
        CHECK_EQ(sign(521, 512, "00FAD06DAA62BA3B25D2FB40133DA757205DE67F5BB0018FEE8C86E1B68C7E75CAA896EB32F1F47C70855836A6D1"
                                "6FCC1466F6D8FBEC67DB89EC0C08B0E996B83538"),
                 std::string("00c328fafcbd79dd77850370c46325d987cb525569fb63c5d3bc53950e6d4c5f174e25a1ee9017b5d450606add152b"
                             "534931d7d4e8455cc91f9b15bf05ec36e377fa00617cce7cf5064806c467f678d3b4080d6f1cc50af26ca209417308"
                             "281b68af282623eaa63e5b5c0723d8b8c37ff0777b1a20f8ccb1dccc43997f1ee0e44da4a67a"));
    }

    // @Pattern's regular expressions: linear, whatever the pattern.
    {
        auto matches = [](const char *pattern, const std::string &text) {
            coil_regex re;
            char why[200];
            bool memory = true;
            if (!coil_regex_compile(pattern, &re, why, sizeof why)) return std::string(why);
            bool ok = coil_regex_matches(&re, text.data(), text.size(), &memory) && memory;
            coil_regex_free(&re);
            return std::string(ok ? "yes" : "no");
        };
        CHECK_EQ(matches("[a-c]+\\d{2,3}", "abc123"), std::string("yes"));
        CHECK_EQ(matches("[a-c]+\\d{2,3}", "abc1234"), std::string("no"));
        CHECK_EQ(matches("^(?=.*[A-Z])(?=.*\\d).{8,}$", "Passw0rdx"), std::string("yes"));
        CHECK_EQ(matches("^(?=.*[A-Z])(?=.*\\d).{8,}$", "password1"), std::string("no"));
        CHECK_EQ(matches("(a|aa)+$", std::string(50000, 'a') + "b"), std::string("no"));
        CHECK_EQ(matches("[a-", ""), std::string("Unclosed character class near index 3"));
    }

    std::printf("unit: %d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
