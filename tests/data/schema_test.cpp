// The schema tool (coil/data/schema.hpp), on the database of a URL:
//   schema_test jdbc:sqlite::memory:
#include <coil/data/data.hpp>
#include <coil/data/schema.hpp>

#include <cstdio>

using namespace coil::data;

static int failures = 0;

static void check(bool ok, const char *what) {
    if (ok) return;
    ++failures;
    std::printf("FAIL: %s\n", what);
}

template <class F>
static std::string error_of(F &&f) {
    try {
        f();
    } catch (const SQLException &e) {
        return e.getMessage();
    }
    return "";
}

static bool has(const std::string &s, const char *part) { return s.find(part) != std::string::npos; }

int main(int argc, char **argv) {
    if (argc != 2) return 2;
    std::unique_ptr<Connection> db = DriverManager::getConnection(argv[1]);
    bool mysql = db->product_name() == "MySQL";
    auto q = [&](const std::string &name) { return mysql ? "`" + name + "`" : "\"" + name + "\""; };
    if (db->product_name().find("SQLite") == 0) db->execute("pragma foreign_keys = on");
    // "order" and "group" are SQL keywords.
    for (const char *t : {"line", "note", "order_all", "order", "other_table", "no_id"}) {
        db->execute("drop table if exists " + q(t));
    }
    db->execute("create table other_table (x int)");
    db->execute("insert into other_table values (7)");

    std::vector<std::string> changes, sql;
    Schema schema(
        *db, [&](const std::string &s) { changes.push_back(s); }, [&](const std::string &s) { sql.push_back(s); });

    const ColumnDef id = {"id", ColumnType::Int, 255, false, false, true, true};
    std::vector<TableDef> first = {{"t.Order",
                                    "order",
                                    {id,
                                     {"group", ColumnType::String, 255, false, true, false, false},
                                     {"long_text", ColumnType::String, 100000, true, false, false, false},
                                     {"huge_text", ColumnType::String, 20000000, true, false, false, false},
                                     {"d", ColumnType::Double, 255, true, false, false, false},
                                     {"f", ColumnType::Float, 255, true, false, false, false},
                                     {"b", ColumnType::Boolean, 255, true, false, false, false},
                                     {"c", ColumnType::Char, 255, true, false, false, false},
                                     {"day", ColumnType::Date, 255, true, false, false, false},
                                     {"local", ColumnType::DateTime, 255, true, false, false, false},
                                     {"instant", ColumnType::Instant, 255, true, false, false, false},
                                     {"uuid", ColumnType::UUID, 255, true, false, false, false}}}};
    check(has(error_of([&] { schema.validate(first); }), "missing table [order]"), "validate: no table");
    schema.update(first);
    check(changes.size() == 1 && sql.size() == 1, "the table is created");
    schema.validate(first);
    schema.update(first);
    check(changes.size() == 1 && sql.size() == 1, "a second update does nothing");

    // Every column takes a value of its type, and the ids count up.
    std::string insert = "insert into " + q("order") + " (" + q("group") +
                         ", long_text, huge_text, d, f, b, c, day, local, instant, uuid) values "
                         "(?, ?, ?, ?, ?, ?, ?, '2026-12-13', '2026-12-13 10:11:12.123456', "
                         "'2026-12-13 10:11:12.123456', '123e4567-e89b-12d3-a456-426614174000')";
    auto add = [&](const std::string &group) {
        db->execute(insert, {SqlValue::of_text(group), SqlValue::of_text(std::string(100000, 'x')),
                             SqlValue::of_text("huge"), SqlValue::of_double(1.5), SqlValue::of_double(0.5),
                             SqlValue::of_bool(true), SqlValue::of_text("c")});
    };
    add("a");
    add("b");
    check(!error_of([&] { add("a"); }).empty(), "a unique column");
    Result r = db->execute("select id, long_text, b, local, uuid from " + q("order") + " order by id");
    check(r.rows.size() == 2 && r.rows[0][0].as_int() == 1 && r.rows[1][0].as_int() == 2, "generated ids");
    check(r.rows[0][1].as_text().size() == 100000 && r.rows[0][2].as_bool(), "values");
    check(r.rows[0][3].as_text() == "2026-12-13 10:11:12.123456", "microseconds");
    check(r.rows[0][4].as_text() == "123e4567-e89b-12d3-a456-426614174000", "a UUID");

    // New fields: the rows stay.
    std::vector<TableDef> second = first;
    second[0].columns.push_back({"note", ColumnType::String, 50, true, false, false, false});
    second[0].columns.push_back({"code", ColumnType::Int, 255, true, true, false, false});
    check(has(error_of([&] { schema.validate(second); }), "missing column [note] in table [order]"),
          "validate: no column");
    schema.update(second);
    schema.validate(second);
    check(changes.size() == 3, "two columns are added");
    db->execute("update " + q("order") + " set code = 5 where id = 1");
    check(!error_of([&] { db->execute("update " + q("order") + " set code = 5 where id = 2"); }).empty(),
          "an added unique column");
    // Columns that no field has stay, too.
    schema.update(first);
    schema.validate(second);
    check(changes.size() == 3, "nothing is dropped");
    check(db->execute("select * from " + q("order")).rows.size() == 2, "the rows are still there");

    // Relations: a column in a new table, one that is added, and a join table.
    static std::vector<TableDef> order;
    order = first;
    auto refers = []() -> const TableDef & { return order[0]; };
    std::vector<TableDef> third = {{"t.Line", "line", {id}}};
    schema.update(third);
    third[0].columns.push_back({"order_id", ColumnType::Int, 255, true, false, false, false, "order", refers});
    third.push_back(
        {"t.Note", "note", {id, {"order_id", ColumnType::Int, 255, false, false, false, false, "order", refers}}});
    third.push_back({"t.Order.all", "order_all", {{"a", ColumnType::Int, 255, false, false, true, false, "a", refers},
                                                  {"b", ColumnType::Int, 255, false, false, true, false, "b", refers}}});
    schema.update(third);
    schema.validate(third);
    for (const char *t : {"line", "note"}) {
        std::string into = std::string("insert into ") + t + " (order_id) values ";
        check(error_of([&] { db->execute(into + "(1)"); }).empty(), "a row that exists");
        check(!error_of([&] { db->execute(into + "(99)"); }).empty(), "a row that doesn't exist");
    }
    db->execute("insert into order_all values (1, 1), (1, 2)");
    check(!error_of([&] { db->execute("insert into order_all values (1, 2)"); }).empty(), "a pair only once");
    check(!error_of([&] { db->execute("delete from " + q("order") + " where id = 2"); }).empty(), "a row in use");

    db->execute("create table no_id (name varchar(10))");
    check(has(error_of([&] { schema.update({{"t.NoId", "no_id", {id}}}); }), "has no column 'id'"),
          "a table without the @Id column");
    check(db->execute("select x from other_table").rows.at(0).at(0).as_int() == 7, "another table is left alone");

    for (const char *t : {"line", "note", "order_all", "order", "other_table", "no_id"}) db->execute("drop table " + q(t));
    if (!failures) std::printf("ok\n");
    return failures != 0;
}
