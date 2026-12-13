// coil.data's driver layer: what java.sql (JDBC) is to Spring. One
// Connection interface with three drivers behind it: SQLite (the vendored
// amalgamation), PostgreSQL (protocol v3) and MySQL (client/server
// protocol 10). The PostgreSQL and MySQL clients speak the wire protocol
// themselves, so Coil programs need no client library on any platform.
//
// Results are read in full before execute() returns, as pgjdbc and
// Connector/J do by default. Statements use JDBC's `?` placeholders on every
// driver.
#pragma once

#include <coil/runtime.hpp>

#include <cstdint>
#include <cstring>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace coil {
namespace data {

// java.sql.SQLException: a message, the five-character SQLState (08001
// cannot connect, 08006 connection lost, 28P01/28000 bad password, 42601
// syntax, 23505 unique violation, ...) and the vendor's own error code.
class SQLException : public Panic {
public:
    SQLException(std::string message, std::string sql_state = "", int error_code = 0)
        : Panic("SQLException: " + message), message_(std::move(message)), sql_state_(std::move(sql_state)),
          error_code_(error_code) {}
    const std::string &getMessage() const { return message_; }
    const std::string &getSQLState() const { return sql_state_; }
    int getErrorCode() const { return error_code_; }

private:
    std::string message_, sql_state_;
    int error_code_;
};

// A parameter or a column value. Drivers store a column in the closest kind
// and keep the database's own type name in Column::type_name.
class SqlValue {
public:
    enum class Kind { Null, Int, Double, Bool, Text, Bytes };

    SqlValue() = default;
    static SqlValue of_int(std::int64_t v) {
        SqlValue x;
        x.kind_ = Kind::Int;
        x.i_ = v;
        return x;
    }
    static SqlValue of_double(double v) {
        SqlValue x;
        x.kind_ = Kind::Double;
        x.d_ = v;
        return x;
    }
    static SqlValue of_bool(bool v) {
        SqlValue x;
        x.kind_ = Kind::Bool;
        x.i_ = v;
        return x;
    }
    static SqlValue of_text(std::string v) {
        SqlValue x;
        x.kind_ = Kind::Text;
        x.s_ = std::move(v);
        return x;
    }
    // Text that stands for another type (a date, a UUID): PostgreSQL finds
    // out which, instead of taking it for a varchar.
    static SqlValue of_untyped(std::string v) {
        SqlValue x = of_text(std::move(v));
        x.untyped_ = true;
        return x;
    }
    static SqlValue of_bytes(std::string v) {
        SqlValue x;
        x.kind_ = Kind::Bytes;
        x.s_ = std::move(v);
        return x;
    }

    Kind kind() const { return kind_; }
    bool is_null() const { return kind_ == Kind::Null; }
    bool is_untyped() const { return untyped_; }

    // JDBC getters convert between kinds (getString on an INTEGER, getLong on
    // '42'); a value that does not convert throws SQLException 22018.
    std::int64_t as_int() const {
        switch (kind_) {
        case Kind::Int:
        case Kind::Bool: return i_;
        case Kind::Double: return static_cast<std::int64_t>(d_);
        case Kind::Text: {
            const char *b = s_.data(), *e = b + s_.size();
            while (b < e && *b == ' ') ++b;
            std::int64_t v = 0;
            auto r = std::from_chars(b, e, v);
            if (r.ec == std::errc() && r.ptr == e) return v;
            double d = 0;
            auto rd = std::from_chars(b, e, d);
            if (rd.ec == std::errc() && rd.ptr == e) return static_cast<std::int64_t>(d);
            break;
        }
        default: break;
        }
        throw SQLException("Cannot convert value '" + as_text() + "' to an integer", "22018");
    }
    double as_double() const {
        switch (kind_) {
        case Kind::Int:
        case Kind::Bool: return static_cast<double>(i_);
        case Kind::Double: return d_;
        case Kind::Text: {
            const char *b = s_.data(), *e = b + s_.size();
            while (b < e && *b == ' ') ++b;
            double d = 0;
            auto r = std::from_chars(b, e, d);
            if (r.ec == std::errc() && r.ptr == e) return d;
            if (s_ == "NaN") return std::numeric_limits<double>::quiet_NaN();
            if (s_ == "Infinity") return std::numeric_limits<double>::infinity();
            if (s_ == "-Infinity") return -std::numeric_limits<double>::infinity();
            break;
        }
        default: break;
        }
        throw SQLException("Cannot convert value '" + as_text() + "' to a floating-point number", "22018");
    }
    bool as_bool() const {
        switch (kind_) {
        case Kind::Int:
        case Kind::Bool: return i_ != 0;
        case Kind::Double: return d_ != 0;
        case Kind::Text: {
            // pgjdbc's BooleanTypeUtil: 1/0, true/false, t/f, yes/no, y/n, on/off
            std::string t;
            for (char c : s_)
                if (c != ' ') t += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (t == "1" || t == "true" || t == "t" || t == "yes" || t == "y" || t == "on") return true;
            if (t == "0" || t == "false" || t == "f" || t == "no" || t == "n" || t == "off") return false;
            break;
        }
        default: break;
        }
        throw SQLException("Cannot convert value '" + as_text() + "' to a boolean", "22018");
    }
    // The text form: what getString returns.
    std::string as_text() const {
        switch (kind_) {
        case Kind::Null: return "null";
        case Kind::Int: return std::to_string(i_);
        case Kind::Bool: return i_ ? "true" : "false";
        case Kind::Double: return rt::str(d_);
        case Kind::Text:
        case Kind::Bytes: return s_;
        }
        return "";
    }
    const std::string &raw() const { return s_; } // Text or Bytes contents

    bool operator==(const SqlValue &o) const {
        return kind_ == o.kind_ && i_ == o.i_ && (kind_ != Kind::Double || d_ == o.d_) && s_ == o.s_;
    }

private:
    Kind kind_ = Kind::Null;
    bool untyped_ = false;
    std::int64_t i_ = 0;
    double d_ = 0;
    std::string s_;
};

struct Column {
    std::string name;      // the column label: `SELECT id AS key` is "key"
    std::string type_name; // the database's name: int4, VARCHAR, INTEGER, ...
};

using Row = std::vector<SqlValue>;

// The outcome of one statement. A query has columns (and maybe no rows); an
// INSERT/UPDATE/DELETE/DDL has update_count (JDBC's -1 for a query).
struct Result {
    std::vector<Column> columns;
    std::vector<Row> rows;
    std::int64_t update_count = -1;
    // The key of the last inserted row: SQLite's last_insert_rowid() and
    // MySQL's LAST_INSERT_ID(). PostgreSQL reports keys through RETURNING.
    std::optional<std::int64_t> generated_key;

    bool is_query() const { return !columns.empty(); }
    // The index of a column label, case-insensitive as in JDBC; -1 if absent.
    int find_column(const std::string &label) const {
        for (std::size_t i = 0; i < columns.size(); ++i)
            if (equals_ignore_case(columns[i].name, label)) return static_cast<int>(i);
        return -1;
    }

    static bool equals_ignore_case(const std::string &a, const std::string &b) {
        if (a.size() != b.size()) return false;
        for (std::size_t i = 0; i < a.size(); ++i)
            if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i])))
                return false;
        return true;
    }
};

// One session with a database. Not thread-safe: use one per thread, as with
// JDBC. Auto-commit is on until begin().
class Connection {
public:
    virtual ~Connection() = default;

    // Runs one statement with `?` parameters bound in order. A parameter
    // count that does not match the statement throws SQLException 07001.
    virtual Result execute(const std::string &sql, const std::vector<SqlValue> &params = {}) = 0;

    virtual void begin() { execute("BEGIN"); }
    virtual void commit() { execute("COMMIT"); }
    virtual void rollback() { execute("ROLLBACK"); }
    virtual bool in_transaction() const = 0;

    // Connection.isValid: a round trip that succeeds.
    virtual bool is_valid() {
        if (is_closed()) return false;
        try {
            execute("SELECT 1");
            return true;
        } catch (const SQLException &) {
            return false;
        }
    }
    virtual void close() = 0;
    virtual bool is_closed() const = 0;

    // DatabaseMetaData.getDatabaseProductName / Version.
    virtual std::string product_name() const = 0;
    virtual std::string product_version() const = 0;
};

// ---- URLs -----------------------------------------------------------------

// A parsed JDBC URL:
//   jdbc:sqlite:app.db   jdbc:sqlite::memory:   jdbc:sqlite:file:x.db?mode=ro
//   jdbc:postgresql://host[:port][/database][?key=value&...]
//   jdbc:mysql://host[:port][/database][?key=value&...]
//   postgres://user:password@host/database, as hosting services give them
// The "jdbc:" prefix is optional. Query parameters become properties
// (user, password, connectTimeout, ...); explicit credentials win over them.
struct DataSourceUrl {
    std::string scheme; // sqlite, postgresql, mysql
    std::string host;
    int port = 0;
    std::string database; // SQLite: the path, ":memory:" or a file: URI
    std::map<std::string, std::string> props;

    std::string prop(const std::string &key, const std::string &dflt = "") const {
        auto it = props.find(key);
        return it == props.end() ? dflt : it->second;
    }
};

namespace detail {

inline std::string url_decode(const std::string &s, bool plus_is_space = true) {
    std::string out;
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size() && std::isxdigit(static_cast<unsigned char>(s[i + 1])) &&
            std::isxdigit(static_cast<unsigned char>(s[i + 2]))) {
            out += static_cast<char>(std::stoi(s.substr(i + 1, 2), nullptr, 16));
            i += 2;
        } else {
            out += s[i] == '+' && plus_is_space ? ' ' : s[i];
        }
    }
    return out;
}

inline void parse_query(const std::string &q, std::map<std::string, std::string> &props) {
    std::size_t i = 0;
    while (i <= q.size()) {
        std::size_t amp = q.find('&', i);
        if (amp == std::string::npos) amp = q.size();
        std::string kv = q.substr(i, amp - i);
        if (!kv.empty()) {
            std::size_t eq = kv.find('=');
            std::string k = url_decode(kv.substr(0, eq));
            props[k] = eq == std::string::npos ? "" : url_decode(kv.substr(eq + 1));
        }
        i = amp + 1;
    }
}

} // namespace detail

inline DataSourceUrl parse_url(const std::string &url) {
    std::string u = url;
    if (u.rfind("jdbc:", 0) == 0) u = u.substr(5);
    DataSourceUrl r;
    std::size_t colon = u.find(':');
    if (colon == std::string::npos) throw SQLException("No suitable driver found for " + url, "08001");
    r.scheme = u.substr(0, colon);
    std::string rest = u.substr(colon + 1);
    if (r.scheme == "sqlite") {
        if (rest.empty()) rest = ":memory:"; // sqlite-jdbc: an empty path is an in-memory database
        r.database = rest;
        return r;
    }
    if (r.scheme == "postgres") r.scheme = "postgresql";
    if (r.scheme != "postgresql" && r.scheme != "mysql")
        throw SQLException("No suitable driver found for " + url, "08001");
    if (rest.rfind("//", 0) != 0) throw SQLException("Malformed URL: " + url + " (expected //host)", "08001");
    rest = rest.substr(2);
    std::size_t q = rest.find('?');
    if (q != std::string::npos) {
        detail::parse_query(rest.substr(q + 1), r.props);
        rest = rest.substr(0, q);
    }
    std::size_t slash = rest.find('/');
    std::string hostport = rest.substr(0, slash);
    if (slash != std::string::npos) r.database = detail::url_decode(rest.substr(slash + 1));
    std::size_t at = hostport.rfind('@');
    if (at != std::string::npos) {
        std::string login = hostport.substr(0, at);
        hostport = hostport.substr(at + 1);
        std::size_t c = login.find(':');
        r.props["user"] = detail::url_decode(login.substr(0, c), false);
        if (c != std::string::npos) r.props["password"] = detail::url_decode(login.substr(c + 1), false);
    }
    std::string port;
    if (!hostport.empty() && hostport[0] == '[') { // [::1]:5432
        std::size_t close = hostport.find(']');
        if (close == std::string::npos) throw SQLException("Malformed URL: " + url, "08001");
        r.host = hostport.substr(1, close - 1);
        if (close + 1 < hostport.size() && hostport[close + 1] == ':') port = hostport.substr(close + 2);
    } else {
        std::size_t c = hostport.rfind(':');
        r.host = hostport.substr(0, c);
        if (c != std::string::npos) port = hostport.substr(c + 1);
    }
    if (r.host.empty()) r.host = "localhost";
    r.port = r.scheme == "postgresql" ? 5432 : 3306;
    if (!port.empty()) {
        int p = 0;
        auto res = std::from_chars(port.data(), port.data() + port.size(), p);
        if (res.ec != std::errc() || res.ptr != port.data() + port.size() || p <= 0 || p > 65535)
            throw SQLException("Malformed URL: " + url + " (bad port '" + port + "')", "08001");
        r.port = p;
    }
    return r;
}

// ---- Placeholders -----------------------------------------------------------

// Finds the `?` placeholders of a statement, skipping string literals,
// quoted identifiers, comments and PostgreSQL dollar-quoted strings. Returns
// their byte offsets. `??` is not special (pgjdbc's escape for the ? operator
// is not supported).
inline std::vector<std::size_t> find_placeholders(const std::string &sql, bool backslash_escapes, bool dollar_quotes) {
    std::vector<std::size_t> out;
    std::size_t n = sql.size();
    for (std::size_t i = 0; i < n; ++i) {
        char c = sql[i];
        if (c == '\'' || c == '"' || c == '`') {
            for (++i; i < n; ++i) {
                if (backslash_escapes && sql[i] == '\\' && c != '`') {
                    ++i;
                } else if (sql[i] == c) {
                    if (i + 1 < n && sql[i + 1] == c) ++i; // doubled quote
                    else break;
                }
            }
        } else if (c == '-' && i + 1 < n && sql[i + 1] == '-') {
            while (i < n && sql[i] != '\n') ++i;
        } else if (c == '#' && backslash_escapes) { // MySQL comment
            while (i < n && sql[i] != '\n') ++i;
        } else if (c == '/' && i + 1 < n && sql[i + 1] == '*') {
            std::size_t end = sql.find("*/", i + 2);
            i = end == std::string::npos ? n : end + 1;
        } else if (c == '$' && dollar_quotes) {
            // $tag$ ... $tag$, where tag is empty or an identifier not starting with a digit
            std::size_t j = i + 1;
            while (j < n && (std::isalnum(static_cast<unsigned char>(sql[j])) || sql[j] == '_')) ++j;
            bool ident_ok = j == i + 1 || !std::isdigit(static_cast<unsigned char>(sql[i + 1]));
            bool after_word = i > 0 && (std::isalnum(static_cast<unsigned char>(sql[i - 1])) || sql[i - 1] == '_');
            if (j < n && sql[j] == '$' && ident_ok && !after_word) {
                std::string tag = sql.substr(i, j - i + 1);
                std::size_t end = sql.find(tag, j + 1);
                i = end == std::string::npos ? n : end + tag.size() - 1;
            }
        } else if (c == '?') {
            out.push_back(i);
        }
    }
    return out;
}

inline void check_param_count(std::size_t expected, std::size_t given) {
    if (expected != given)
        throw SQLException("The statement has " + std::to_string(expected) + " parameter" +
                               (expected == 1 ? "" : "s") + " but " + std::to_string(given) +
                               (given == 1 ? " was" : " were") + " given",
                           "07001");
}

} // namespace data
} // namespace coil
