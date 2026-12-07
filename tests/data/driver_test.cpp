// coil.data driver conformance: the same checks on every backend.
//   driver_test <jdbc-url> [user] [password]
// The database must be empty or disposable: the test creates and drops
// tables named coil_t*.
#include <coil/runtime.hpp>
#include <coil/data/data.hpp>

#include <cstdio>

using namespace coil::data;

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

// Runs f, which must throw SQLException; returns it (or a marker).
template <class F>
static SQLException expect_error(F f) {
    try {
        f();
    } catch (const SQLException &e) {
        return e;
    }
    return SQLException("(no exception)", "-----");
}

using V = SqlValue;

int main(int argc, char **argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: driver_test <url> [user] [password]\n");
        return 2;
    }
    std::string url = argv[1], user = argc > 2 ? argv[2] : "", password = argc > 3 ? argv[3] : "";
    std::string scheme = parse_url(url).scheme;
    bool pg = scheme == "postgresql", my = scheme == "mysql", lite = scheme == "sqlite";

    std::unique_ptr<Connection> conn;
    try {
        conn = DriverManager::getConnection(url, user, password);
    } catch (const SQLException &e) {
        std::printf("%s: cannot connect: [%s] %s\n", scheme.c_str(), e.getSQLState().c_str(), e.getMessage().c_str());
        return 1;
    }
    Connection &db = *conn;
    CHECK_EQ(db.product_name(), std::string(pg ? "PostgreSQL" : my ? "MySQL" : "SQLite"));
    CHECK(!db.product_version().empty());
    CHECK(db.is_valid());
    CHECK(!db.in_transaction());

    std::string id_col = lite ? "INTEGER PRIMARY KEY" : pg ? "BIGSERIAL PRIMARY KEY" : "BIGINT AUTO_INCREMENT PRIMARY KEY";
    std::string blob = pg ? "BYTEA" : my ? "LONGBLOB" : "BLOB";
    std::string text = my ? "LONGTEXT" : "TEXT"; // MySQL's TEXT stops at 64 KB
    db.execute("DROP TABLE IF EXISTS coil_t");
    Result ddl = db.execute("CREATE TABLE coil_t (id " + id_col +
                            ", name VARCHAR(100) NOT NULL UNIQUE, qty INT, price DOUBLE PRECISION, active BOOLEAN, "
                            "note " + text + ", data " + blob + ")");
    CHECK(!ddl.is_query());
    CHECK_EQ(ddl.update_count, std::int64_t(0));

    // Every parameter kind, and text that needs escaping.
    std::string tricky = "it's a \"test\" \\ with\nnewline, ? and \xc3\xa9t\xc3\xa9 \xf0\x9f\x8c\x80";
    std::string bytes("\x00\x01\xff\x27\x5c", 5);
    const std::string insert = "INSERT INTO coil_t (name, qty, price, active, note, data) VALUES (?, ?, ?, ?, ?, ?)";
    Result ins = db.execute(insert, {V::of_text("alpha"), V::of_int(3), V::of_double(2.5), V::of_bool(true),
                                     V::of_text(tricky), V::of_bytes(bytes)});
    CHECK_EQ(ins.update_count, std::int64_t(1));
    if (!pg) CHECK(ins.generated_key && *ins.generated_key == 1);
    db.execute(insert, {V::of_text("beta"), V::of_int(-7), V::of_double(-0.125), V::of_bool(false), V(), V()});
    db.execute(insert, {V::of_text("gamma"), V(), V(), V(), V::of_text(""), V::of_bytes("")});

    Result all = db.execute("SELECT id, name, qty, price, active, note, data FROM coil_t ORDER BY id");
    CHECK(all.is_query());
    CHECK_EQ(all.update_count, std::int64_t(-1));
    CHECK_EQ(all.rows.size(), std::size_t(3));
    CHECK_EQ(all.columns.size(), std::size_t(7));
    CHECK_EQ(all.find_column("NAME"), 1);
    CHECK_EQ(all.find_column("missing"), -1);
    if (all.rows.size() == 3) {
        const Row &a = all.rows[0], &b = all.rows[1], &g = all.rows[2];
        CHECK_EQ(a[0].as_int(), std::int64_t(1));
        CHECK_EQ(a[1].as_text(), std::string("alpha"));
        CHECK_EQ(a[2].as_int(), std::int64_t(3));
        CHECK_EQ(a[3].as_double(), 2.5);
        CHECK_EQ(a[4].as_bool(), true);
        CHECK_EQ(a[5].as_text(), tricky);
        CHECK_EQ(a[6].raw(), bytes);
        CHECK(a[6].kind() == V::Kind::Bytes);
        CHECK_EQ(b[2].as_int(), std::int64_t(-7));
        CHECK_EQ(b[3].as_double(), -0.125);
        CHECK_EQ(b[4].as_bool(), false);
        CHECK(b[5].is_null());
        CHECK(b[6].is_null());
        CHECK(g[2].is_null() && g[3].is_null() && g[4].is_null());
        CHECK_EQ(g[5].as_text(), std::string(""));
        CHECK(!g[5].is_null());
        CHECK_EQ(g[6].raw(), std::string(""));
        if (pg) CHECK(a[4].kind() == V::Kind::Bool);
        if (my) CHECK(a[4].kind() == V::Kind::Bool); // TINYINT(1) reads as a boolean
        if (!lite) CHECK(a[2].kind() == V::Kind::Int);
    }

    // Parameters in WHERE, expressions, labels.
    Result one = db.execute("SELECT qty * 2 AS doubled FROM coil_t WHERE name = ?", {V::of_text("alpha")});
    CHECK_EQ(one.rows.size(), std::size_t(1));
    CHECK_EQ(one.columns[0].name, std::string("doubled"));
    if (!one.rows.empty()) CHECK_EQ(one.rows[0][0].as_int(), std::int64_t(6));
    Result by_text = db.execute("SELECT id FROM coil_t WHERE note = ?", {V::of_text(tricky)});
    CHECK_EQ(by_text.rows.size(), std::size_t(1));
    Result none = db.execute("SELECT id, name FROM coil_t WHERE id < ?", {V::of_int(0)});
    CHECK(none.is_query());
    CHECK_EQ(none.columns.size(), std::size_t(2));
    CHECK_EQ(none.rows.size(), std::size_t(0));
    Result lit = db.execute("SELECT '?' AS q, 1 + 1 AS two");
    CHECK_EQ(lit.rows.size(), std::size_t(1));
    if (!lit.rows.empty()) {
        CHECK_EQ(lit.rows[0][0].as_text(), std::string("?"));
        CHECK_EQ(lit.rows[0][1].as_int(), std::int64_t(2));
    }

    // Update counts.
    CHECK_EQ(db.execute("UPDATE coil_t SET qty = ? WHERE id > ?", {V::of_int(10), V::of_int(1)}).update_count,
             std::int64_t(2));
    // Matched rows, not changed rows (Connector/J's useAffectedRows=false).
    CHECK_EQ(db.execute("UPDATE coil_t SET qty = 10 WHERE id > 1").update_count, std::int64_t(2));
    CHECK_EQ(db.execute("DELETE FROM coil_t WHERE id = ?", {V::of_int(99)}).update_count, std::int64_t(0));

    // Transactions.
    auto count = [&] { return db.execute("SELECT COUNT(*) FROM coil_t").rows.at(0).at(0).as_int(); };
    std::int64_t before = count();
    db.begin();
    CHECK(db.in_transaction());
    db.execute(insert, {V::of_text("rolled back"), V(), V(), V(), V(), V()});
    CHECK_EQ(count(), before + 1);
    db.rollback();
    CHECK(!db.in_transaction());
    CHECK_EQ(count(), before);
    db.begin();
    db.execute(insert, {V::of_text("committed"), V(), V(), V(), V(), V()});
    db.commit();
    CHECK(!db.in_transaction());
    CHECK_EQ(count(), before + 1);

    // Errors carry SQLStates, and the connection stays usable.
    SQLException syntax = expect_error([&] { db.execute("SELEC 1"); });
    CHECK_EQ(syntax.getSQLState(), std::string(pg ? "42601" : my ? "42000" : "HY000"));
    if (my) CHECK_EQ(syntax.getErrorCode(), 1064);
    SQLException dup = expect_error([&] { db.execute(insert, {V::of_text("alpha"), V(), V(), V(), V(), V()}); });
    CHECK_EQ(dup.getSQLState(), std::string(my ? "23000" : "23505"));
    if (my) CHECK_EQ(dup.getErrorCode(), 1062);
    SQLException notnull = expect_error([&] { db.execute(insert, {V(), V(), V(), V(), V(), V()}); });
    CHECK_EQ(notnull.getSQLState(), std::string(my ? "23000" : "23502"));
    SQLException params = expect_error([&] { db.execute("SELECT * FROM coil_t WHERE id = ?"); });
    CHECK_EQ(params.getSQLState(), std::string("07001"));
    CHECK_EQ(params.getMessage(), std::string("The statement has 1 parameter but 0 were given"));
    SQLException params2 = expect_error([&] { db.execute("SELECT 1", {V::of_int(1)}); });
    CHECK_EQ(params2.getSQLState(), std::string("07001"));
    SQLException missing = expect_error([&] { db.execute("SELECT * FROM coil_missing_table"); });
    CHECK_EQ(missing.getSQLState(), std::string(pg ? "42P01" : my ? "42S02" : "HY000"));
    CHECK(db.is_valid());
    CHECK_EQ(count(), before + 1);
    // An error inside a transaction: PostgreSQL aborts it until ROLLBACK (25P02).
    db.begin();
    expect_error([&] { db.execute("SELEC 1"); });
    if (pg) CHECK_EQ(expect_error([&] { db.execute("SELECT 1"); }).getSQLState(), std::string("25P02"));
    db.rollback();
    CHECK(!db.in_transaction());
    CHECK_EQ(count(), before + 1);

    // A large value: several MySQL packets (> 16 MB) and PostgreSQL messages.
    std::string big(17 * 1024 * 1024 + 3, 'x');
    for (std::size_t i = 0; i < big.size(); i += 4093) big[i] = static_cast<char>('a' + i % 26);
    db.execute("UPDATE coil_t SET note = ? WHERE name = ?", {V::of_text(big), V::of_text("beta")});
    Result back = db.execute("SELECT note FROM coil_t WHERE name = 'beta'");
    CHECK(back.rows.size() == 1 && back.rows[0][0].as_text() == big);
    CHECK(db.execute("SELECT LENGTH(note) FROM coil_t WHERE name = 'beta'").rows.at(0).at(0).as_int() ==
          static_cast<std::int64_t>(big.size()));

    // Several statements in one call (no parameters): the last result counts.
    if (!my) { // Connector/J: allowMultiQueries=false
        Result multi = db.execute("CREATE TABLE coil_t2 (x INT); INSERT INTO coil_t2 VALUES (1); SELECT x + 1 AS y FROM coil_t2");
        CHECK(multi.rows.size() == 1 && multi.rows[0][0].as_int() == 2);
        db.execute("DROP TABLE coil_t2");
    }
    if (my) CHECK_EQ(expect_error([&] { db.execute("  "); }).getErrorCode(), 1065); // Query was empty
    else CHECK_EQ(db.execute("  ").update_count, std::int64_t(0));

    db.execute("DROP TABLE coil_t");
    db.close();
    CHECK(db.is_closed());
    CHECK(!db.is_valid());
    CHECK_EQ(expect_error([&] { db.execute("SELECT 1"); }).getSQLState(), std::string("08003"));

    // Connection failures.
    if (!lite) {
        DataSourceUrl u = parse_url(url);
        std::string bad_pw_url = url;
        SQLException auth = expect_error([&] { DriverManager::getConnection(url, user.empty() ? u.prop("user") : user, "wrong-password"); });
        CHECK_EQ(auth.getSQLState(), std::string(pg ? "28P01" : "28000"));
        if (my) CHECK_EQ(auth.getErrorCode(), 1045);
        std::string unreachable = std::string("jdbc:") + scheme + "://127.0.0.1:1/x?connectTimeout=2";
        SQLException refused = expect_error([&] { DriverManager::getConnection(unreachable, "u", "p"); });
        CHECK_EQ(refused.getSQLState(), std::string(pg ? "08001" : "08S01"));
    } else {
        SQLException cant = expect_error([] { DriverManager::getConnection("jdbc:sqlite:/nonexistent-dir/x.db"); });
        CHECK_EQ(cant.getSQLState(), std::string("08001"));
    }

    std::printf("%s: %d checks, %d failed\n", scheme.c_str(), checks, failures);
    return failures ? 1 : 0;
}
