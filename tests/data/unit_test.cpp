// Unit tests that need no database server: hashing vectors, SCRAM, base64, URL
// parsing, placeholder scanning, value conversions, the connection pool's
// limit and cron expressions.
#include <coil/boot/boot.hpp>
#include <coil/data/data.hpp>
#include <coil/data/session.hpp>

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

    std::printf("unit: %d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
