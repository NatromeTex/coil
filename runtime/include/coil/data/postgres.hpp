// coil.data's PostgreSQL driver: frontend/backend protocol 3.0, written
// against the protocol documentation and pgjdbc's behaviour.
//
// - Authentication: trust, cleartext, MD5 and SCRAM-SHA-256 (no channel
//   binding). No TLS yet: the driver never asks for SSL (sslmode=disable).
// - Statements with parameters use the extended protocol (Parse/Bind/
//   Execute on the unnamed statement), `?` rewritten to $1, $2, ... as pgjdbc
//   does. Parameters are sent as text with pgjdbc's types: int8, float8,
//   bool, varchar (or unspecified with stringtype=unspecified), bytea.
// - Statements without parameters use the simple protocol, so a script of
//   several statements runs in one call; the last statement's result is
//   returned.
// - Results come back in text format and are converted by type OID.
#pragma once

#include <coil/security/crypto.hpp>
#include <coil/data/driver.hpp>
#include <coil/net/socket.hpp>

namespace coil {
namespace data {

class PostgresConnection : public Connection {
public:
    PostgresConnection(const DataSourceUrl &url, const std::string &user, const std::string &password)
        : user_(user.empty() ? url.prop("user") : user), password_(password.empty() ? url.prop("password") : password) {
        unspecified_strings_ = url.prop("stringtype") == "unspecified";
        std::string database = url.database.empty() ? user_ : url.database;
        int timeout_s = 10; // pgjdbc's connectTimeout default, in seconds
        if (!url.prop("connectTimeout").empty()) timeout_s = std::atoi(url.prop("connectTimeout").c_str());
        try {
            io_ = net::connect(url.host, url.port, timeout_s * 1000);
        } catch (const net::IoError &e) {
            throw SQLException(std::string("Connection to ") + url.host + ":" + std::to_string(url.port) +
                                   " refused. Check that the hostname and port are correct and that the postmaster "
                                   "is accepting TCP/IP connections. (" + e.what() + ")",
                               "08001");
        }
        try {
            startup(database, url.prop("ApplicationName", "Coil"));
        } catch (const net::IoError &e) {
            io_.close();
            throw SQLException(std::string("An I/O error occurred while sending to the backend: ") + e.what(), "08006");
        }
    }
    ~PostgresConnection() override { close(); }

    Result execute(const std::string &sql, const std::vector<SqlValue> &params = {}) override {
        if (!io_.is_open()) throw SQLException("This connection has been closed.", "08003");
        std::vector<std::size_t> marks = find_placeholders(sql, false, true);
        check_param_count(marks.size(), params.size());
        try {
            return marks.empty() ? simple_query(sql) : extended_query(sql, marks, params);
        } catch (const net::IoError &e) {
            io_.close();
            throw SQLException(std::string("An I/O error occurred while sending to the backend: ") + e.what(), "08006");
        }
    }

    bool in_transaction() const override { return tx_status_ == 'T' || tx_status_ == 'E'; }
    void close() override {
        if (!io_.is_open()) return;
        try {
            Msg m('X');
            send(m);
        } catch (const net::IoError &) {
        }
        io_.close();
    }
    bool is_closed() const override { return !io_.is_open(); }
    std::string product_name() const override { return "PostgreSQL"; }
    std::string product_version() const override { return server_version_; }

private:
    // An outgoing message: type byte, then an int32 length that counts itself.
    struct Msg {
        char type;
        std::string body;
        explicit Msg(char t) : type(t) {}
        Msg &i32(std::int32_t v) {
            for (int i = 3; i >= 0; --i) body += static_cast<char>((static_cast<std::uint32_t>(v) >> (8 * i)) & 0xff);
            return *this;
        }
        Msg &i16(std::int16_t v) {
            body += static_cast<char>((static_cast<std::uint16_t>(v) >> 8) & 0xff);
            body += static_cast<char>(static_cast<std::uint16_t>(v) & 0xff);
            return *this;
        }
        Msg &cstr(const std::string &s) {
            body += s;
            body += '\0';
            return *this;
        }
        Msg &bytes(const std::string &s) {
            body += s;
            return *this;
        }
    };

    // An incoming message and a cursor over its body.
    struct In {
        char type = 0;
        std::string body;
        std::size_t p = 0;
        std::int32_t i32() {
            need(4);
            std::uint32_t v = 0;
            for (int i = 0; i < 4; ++i) v = (v << 8) | static_cast<unsigned char>(body[p++]);
            return static_cast<std::int32_t>(v);
        }
        std::int16_t i16() {
            need(2);
            std::uint16_t v = static_cast<std::uint16_t>((static_cast<unsigned char>(body[p]) << 8) |
                                                         static_cast<unsigned char>(body[p + 1]));
            p += 2;
            return static_cast<std::int16_t>(v);
        }
        std::string cstr() {
            std::size_t z = body.find('\0', p);
            if (z == std::string::npos) throw net::IoError("malformed message from the server");
            std::string s = body.substr(p, z - p);
            p = z + 1;
            return s;
        }
        std::string take(std::size_t n) {
            need(n);
            std::string s = body.substr(p, n);
            p += n;
            return s;
        }
        void need(std::size_t n) const {
            if (p + n > body.size()) throw net::IoError("malformed message from the server");
        }
    };

    void send(const Msg &m) {
        std::string out;
        if (m.type) out += m.type;
        std::uint32_t len = static_cast<std::uint32_t>(m.body.size() + 4);
        for (int i = 3; i >= 0; --i) out += static_cast<char>((len >> (8 * i)) & 0xff);
        out += m.body;
        io_.write_all(out);
    }
    void send_many(const std::vector<Msg> &ms) {
        std::string out;
        for (const Msg &m : ms) {
            out += m.type;
            std::uint32_t len = static_cast<std::uint32_t>(m.body.size() + 4);
            for (int i = 3; i >= 0; --i) out += static_cast<char>((len >> (8 * i)) & 0xff);
            out += m.body;
        }
        io_.write_all(out);
    }

    In receive() {
        In m;
        unsigned char hdr[5];
        io_.read_exact(hdr, 5);
        m.type = static_cast<char>(hdr[0]);
        std::uint32_t len = (std::uint32_t(hdr[1]) << 24) | (std::uint32_t(hdr[2]) << 16) |
                            (std::uint32_t(hdr[3]) << 8) | hdr[4];
        if (len < 4) throw net::IoError("malformed message from the server");
        m.body = io_.read_exact(len - 4);
        return m;
    }

    // ErrorResponse / NoticeResponse fields, formatted as pgjdbc's ServerErrorMessage.
    static SQLException error_from(In &m) {
        std::string severity, state, message, detail, hint, position, where;
        for (;;) {
            m.need(1);
            char f = m.body[m.p++];
            if (f == '\0') break;
            std::string v = m.cstr();
            switch (f) {
            case 'S': severity = v; break;
            case 'V': severity = v; break; // non-localized; wins when present
            case 'C': state = v; break;
            case 'M': message = v; break;
            case 'D': detail = v; break;
            case 'H': hint = v; break;
            case 'P': position = v; break;
            case 'W': where = v; break;
            default: break;
            }
        }
        std::string text = severity + ": " + message;
        if (!detail.empty()) text += "\n  Detail: " + detail;
        if (!hint.empty()) text += "\n  Hint: " + hint;
        if (!position.empty()) text += "\n  Position: " + position;
        if (!where.empty()) text += "\n  Where: " + where;
        return SQLException(text, state);
    }

    // ---- Startup and authentication -----------------------------------------

    void startup(const std::string &database, const std::string &app_name) {
        if (user_.empty()) throw SQLException("The user property is missing. It is mandatory.", "08004");
        Msg s(0);
        s.i32(196608); // protocol 3.0
        s.cstr("user").cstr(user_);
        s.cstr("database").cstr(database);
        s.cstr("client_encoding").cstr("UTF8");
        s.cstr("DateStyle").cstr("ISO");
        s.cstr("TimeZone").cstr("UTC");
        s.cstr("extra_float_digits").cstr("3");
        s.cstr("application_name").cstr(app_name);
        s.body += '\0';
        send(s);

        std::string scram_client_first_bare, scram_nonce, scram_auth_message;
        crypto::Bytes scram_salted;
        for (;;) {
            In m = receive();
            if (m.type == 'E') {
                SQLException e = error_from(m);
                io_.close();
                throw e;
            }
            if (m.type == 'R') {
                std::int32_t kind = m.i32();
                switch (kind) {
                case 0: break; // AuthenticationOk
                case 3: {      // cleartext
                    require_password();
                    Msg p('p');
                    p.cstr(password_);
                    send(p);
                    break;
                }
                case 5: { // MD5: "md5" + md5hex(md5hex(password + user) + salt)
                    require_password();
                    std::string salt = m.take(4);
                    std::string inner = crypto::hex(crypto::md5(password_ + user_));
                    Msg p('p');
                    p.cstr("md5" + crypto::hex(crypto::md5(inner + salt)));
                    send(p);
                    break;
                }
                case 10: { // SASL: pick SCRAM-SHA-256
                    bool scram = false;
                    for (std::string mech = m.cstr(); !mech.empty(); mech = m.cstr())
                        if (mech == "SCRAM-SHA-256") scram = true;
                    if (!scram) throw SQLException("None of the server's SASL authentication mechanisms are supported", "28000");
                    require_password();
                    scram_nonce = crypto::base64(crypto::random_bytes(18));
                    scram_client_first_bare = "n=*,r=" + scram_nonce;
                    std::string first = "n,," + scram_client_first_bare;
                    Msg p('p');
                    p.cstr("SCRAM-SHA-256").i32(static_cast<std::int32_t>(first.size())).bytes(first);
                    send(p);
                    break;
                }
                case 11: { // SASLContinue: server-first-message
                    std::string server_first = m.body.substr(4);
                    std::string r, s;
                    std::uint32_t iterations = 0;
                    for (const std::string &attr : split(server_first, ',')) {
                        if (attr.size() < 2 || attr[1] != '=') continue;
                        std::string v = attr.substr(2);
                        if (attr[0] == 'r') r = v;
                        else if (attr[0] == 's') s = v;
                        else if (attr[0] == 'i') iterations = static_cast<std::uint32_t>(std::strtoul(v.c_str(), nullptr, 10));
                    }
                    if (r.rfind(scram_nonce, 0) != 0 || s.empty() || iterations == 0)
                        throw SQLException("Invalid SCRAM server-first-message", "28000");
                    scram_salted = crypto::pbkdf2_sha256(password_, crypto::unbase64(s), iterations);
                    std::string final_no_proof = "c=biws,r=" + r;
                    scram_auth_message = scram_client_first_bare + "," + server_first + "," + final_no_proof;
                    crypto::Bytes client_key = crypto::hmac_sha256(scram_salted, "Client Key");
                    crypto::Bytes signature = crypto::hmac_sha256(crypto::sha256(client_key), scram_auth_message);
                    std::string final_msg = final_no_proof + ",p=" + crypto::base64(crypto::xor_bytes(client_key, signature));
                    Msg p('p');
                    p.bytes(final_msg);
                    send(p);
                    break;
                }
                case 12: { // SASLFinal: verify the server's signature
                    std::string server_final = m.body.substr(4);
                    crypto::Bytes server_key = crypto::hmac_sha256(scram_salted, "Server Key");
                    std::string expect = "v=" + crypto::base64(crypto::hmac_sha256(server_key, scram_auth_message));
                    if (server_final.rfind(expect, 0) != 0)
                        throw SQLException("Invalid SCRAM server signature", "28000");
                    break;
                }
                default:
                    throw SQLException("The authentication type " + std::to_string(kind) +
                                           " is not supported. Check that you have configured the pg_hba.conf file "
                                           "to include the client's IP address or subnet, and that it is using an "
                                           "authentication scheme supported by the driver.",
                                       "28000");
                }
            } else if (m.type == 'S') {
                std::string name = m.cstr(), value = m.cstr();
                if (name == "server_version") server_version_ = value;
            } else if (m.type == 'K') {
                // BackendKeyData: for CancelRequest, not used yet
            } else if (m.type == 'Z') {
                tx_status_ = m.body.empty() ? 'I' : m.body[0];
                return;
            } else if (m.type == 'N') {
                // NoticeResponse: ignored, as pgjdbc only records warnings
            } else {
                throw net::IoError(std::string("unexpected message '") + m.type + "' during startup");
            }
        }
    }

    void require_password() {
        if (password_.empty())
            throw SQLException("The server requested password-based authentication, but no password was provided.",
                               "08004");
    }

    static std::vector<std::string> split(const std::string &s, char sep) {
        std::vector<std::string> out;
        std::size_t i = 0;
        for (;;) {
            std::size_t j = s.find(sep, i);
            out.push_back(s.substr(i, j == std::string::npos ? std::string::npos : j - i));
            if (j == std::string::npos) return out;
            i = j + 1;
        }
    }

    // ---- Queries ------------------------------------------------------------

    Result simple_query(const std::string &sql) {
        Msg q('Q');
        q.cstr(sql);
        send(q);
        return read_results();
    }

    Result extended_query(const std::string &sql, const std::vector<std::size_t> &marks,
                          const std::vector<SqlValue> &params) {
        std::string rewritten;
        std::size_t last = 0;
        for (std::size_t i = 0; i < marks.size(); ++i) {
            rewritten += sql.substr(last, marks[i] - last);
            rewritten += "$" + std::to_string(i + 1);
            last = marks[i] + 1;
        }
        rewritten += sql.substr(last);

        Msg parse('P');
        parse.cstr("").cstr(rewritten).i16(static_cast<std::int16_t>(params.size()));
        for (const SqlValue &v : params) parse.i32(type_oid(v));
        Msg bind('B');
        bind.cstr("").cstr("").i16(0).i16(static_cast<std::int16_t>(params.size())); // all text format
        for (const SqlValue &v : params) {
            if (v.is_null()) {
                bind.i32(-1);
                continue;
            }
            std::string t = param_text(v);
            bind.i32(static_cast<std::int32_t>(t.size())).bytes(t);
        }
        bind.i16(0); // text results
        Msg describe('D');
        describe.bytes(std::string("P", 1)).cstr("");
        Msg exec('E');
        exec.cstr("").i32(0);
        Msg sync('S');
        send_many({parse, bind, describe, exec, sync});
        return read_results();
    }

    std::int32_t type_oid(const SqlValue &v) const {
        switch (v.kind()) {
        case SqlValue::Kind::Int: return 20;     // int8
        case SqlValue::Kind::Double: return 701; // float8
        case SqlValue::Kind::Bool: return 16;
        case SqlValue::Kind::Text: return unspecified_strings_ || v.is_untyped() ? 0 : 1043; // varchar
        case SqlValue::Kind::Bytes: return 17;
        default: return 0; // unspecified: the server infers it
        }
    }

    static std::string param_text(const SqlValue &v) {
        switch (v.kind()) {
        case SqlValue::Kind::Bool: return v.as_bool() ? "t" : "f";
        case SqlValue::Kind::Double: {
            double d = v.as_double();
            if (std::isnan(d)) return "NaN";
            if (std::isinf(d)) return d > 0 ? "Infinity" : "-Infinity";
            char buf[32];
            auto r = std::to_chars(buf, buf + sizeof buf, d);
            return std::string(buf, r.ptr);
        }
        case SqlValue::Kind::Bytes: return "\\x" + crypto::hex(v.raw());
        default: return v.as_text();
        }
    }

    // Reads until ReadyForQuery. Keeps the last statement's result; an
    // ErrorResponse is thrown after the stream is back in sync.
    Result read_results() {
        Result cur, last;
        std::vector<std::int32_t> oids;
        std::optional<SQLException> error;
        bool have = false;
        for (;;) {
            In m = receive();
            switch (m.type) {
            case '1': // ParseComplete
            case '2': // BindComplete
            case 'n': // NoData
            case 'N': // NoticeResponse
            case 'S': // ParameterStatus
                if (m.type == 'S') {
                    std::string name = m.cstr(), value = m.cstr();
                    if (name == "server_version") server_version_ = value;
                }
                break;
            case 'T': { // RowDescription
                cur = Result();
                oids.clear();
                int n = m.i16();
                for (int i = 0; i < n; ++i) {
                    std::string name = m.cstr();
                    m.i32();                    // table oid
                    m.i16();                    // column number
                    std::int32_t oid = m.i32(); // type
                    m.i16();                    // size
                    m.i32();                    // modifier
                    m.i16();                    // format
                    oids.push_back(oid);
                    cur.columns.push_back({name, type_name(oid)});
                }
                break;
            }
            case 'D': { // DataRow
                int n = m.i16();
                Row row;
                row.reserve(static_cast<std::size_t>(n));
                for (int i = 0; i < n; ++i) {
                    std::int32_t len = m.i32();
                    if (len < 0) {
                        row.emplace_back();
                        continue;
                    }
                    row.push_back(decode(oids[static_cast<std::size_t>(i)], m.take(static_cast<std::size_t>(len))));
                }
                cur.rows.push_back(std::move(row));
                break;
            }
            case 'C': { // CommandComplete
                std::string tag = m.cstr();
                if (!cur.is_query()) cur.update_count = update_count(tag);
                last = std::move(cur);
                cur = Result();
                have = true;
                break;
            }
            case 'I': // EmptyQueryResponse
                last = Result();
                last.update_count = 0;
                have = true;
                break;
            case 'E':
                if (!error) error = error_from(m);
                break;
            case 'Z':
                tx_status_ = m.body.empty() ? 'I' : m.body[0];
                if (error) throw *error;
                if (!have) last.update_count = 0;
                return last;
            default: break; // CopyIn/Out etc. are not supported
            }
        }
    }

    // "INSERT 0 3" -> 3, "UPDATE 2" -> 2, "SELECT 5" -> 5, "CREATE TABLE" -> 0.
    static std::int64_t update_count(const std::string &tag) {
        std::size_t sp = tag.rfind(' ');
        if (sp == std::string::npos) return 0;
        std::string verb = tag.substr(0, tag.find(' '));
        if (verb != "INSERT" && verb != "UPDATE" && verb != "DELETE" && verb != "MERGE" && verb != "SELECT" &&
            verb != "COPY" && verb != "MOVE" && verb != "FETCH")
            return 0;
        return std::strtoll(tag.c_str() + sp + 1, nullptr, 10);
    }

    static std::string type_name(std::int32_t oid) {
        switch (oid) {
        case 16: return "bool";
        case 17: return "bytea";
        case 18: return "char";
        case 19: return "name";
        case 20: return "int8";
        case 21: return "int2";
        case 23: return "int4";
        case 25: return "text";
        case 26: return "oid";
        case 114: return "json";
        case 700: return "float4";
        case 701: return "float8";
        case 1042: return "bpchar";
        case 1043: return "varchar";
        case 1082: return "date";
        case 1083: return "time";
        case 1114: return "timestamp";
        case 1184: return "timestamptz";
        case 1186: return "interval";
        case 1700: return "numeric";
        case 2950: return "uuid";
        case 3802: return "jsonb";
        default: return std::to_string(oid);
        }
    }

    static SqlValue decode(std::int32_t oid, std::string text) {
        switch (oid) {
        case 16: return SqlValue::of_bool(text == "t");
        case 20:
        case 21:
        case 23:
        case 26: return SqlValue::of_int(std::strtoll(text.c_str(), nullptr, 10));
        case 700:
        case 701: return SqlValue::of_double(SqlValue::of_text(std::move(text)).as_double());
        case 17: { // bytea hex format: \x0a1b...
            if (text.rfind("\\x", 0) == 0) {
                std::string out;
                for (std::size_t i = 2; i + 1 < text.size(); i += 2)
                    out += static_cast<char>(std::stoi(text.substr(i, 2), nullptr, 16));
                return SqlValue::of_bytes(std::move(out));
            }
            return SqlValue::of_bytes(std::move(text));
        }
        default: return SqlValue::of_text(std::move(text));
        }
    }

    net::Stream io_;
    std::string user_, password_, server_version_;
    char tx_status_ = 'I';
    bool unspecified_strings_ = false;
};

} // namespace data
} // namespace coil
