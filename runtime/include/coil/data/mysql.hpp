// coil.data's MySQL driver: the client/server protocol (handshake v10,
// protocol 4.1), following MySQL Connector/J's defaults.
//
// - Authentication: mysql_native_password and caching_sha2_password (MySQL
//   8's default). Its full authentication over plain TCP encrypts the
//   password with the server's RSA key, which needs
//   allowPublicKeyRetrieval=true as in Connector/J (or the key in
//   serverRSAPublicKeyFile). No TLS yet.
// - Statements are sent as text (COM_QUERY) with the parameters escaped into
//   them, as Connector/J does with useServerPrepStmts=false (its default).
// - UPDATE counts are rows matched, not rows changed (CLIENT_FOUND_ROWS, as
//   Connector/J's useAffectedRows=false). TINYINT(1) reads as a boolean
//   (tinyInt1isBit=true).
#pragma once

#include <coil/security/crypto.hpp>
#include <coil/data/driver.hpp>
#include <coil/net/socket.hpp>

#include <fstream>
#include <sstream>

namespace coil {
namespace data {

class MysqlConnection : public Connection {
public:
    MysqlConnection(const DataSourceUrl &url, const std::string &user, const std::string &password)
        : user_(user.empty() ? url.prop("user") : user), password_(password.empty() ? url.prop("password") : password) {
        allow_key_retrieval_ = url.prop("allowPublicKeyRetrieval") == "true";
        key_file_ = url.prop("serverRSAPublicKeyFile");
        int timeout_ms = std::atoi(url.prop("connectTimeout", "0").c_str());
        try {
            io_ = net::connect(url.host, url.port, timeout_ms);
        } catch (const net::IoError &e) {
            throw SQLException(std::string("Communications link failure\n\nThe driver has not received any packets "
                                           "from the server. (") + e.what() + ")",
                               "08S01");
        }
        try {
            handshake(url.database);
        } catch (const net::IoError &e) {
            io_.close();
            throw SQLException(std::string("Communications link failure: ") + e.what(), "08S01");
        }
    }
    ~MysqlConnection() override { close(); }

    Result execute(const std::string &sql, const std::vector<SqlValue> &params = {}) override {
        if (!io_.is_open()) throw SQLException("No operations allowed after connection closed.", "08003");
        std::string text = params.empty() && find_placeholders(sql, backslash_escapes(), false).empty()
                               ? sql
                               : interpolate(sql, params);
        try {
            seq_ = 0;
            write_packet(std::string(1, '\x03') + text); // COM_QUERY
            return read_results();
        } catch (const net::IoError &e) {
            io_.close();
            throw SQLException(std::string("Communications link failure: ") + e.what(), "08S01");
        }
    }

    void begin() override { execute("START TRANSACTION"); }
    bool in_transaction() const override { return status_ & 0x0001; } // SERVER_STATUS_IN_TRANS
    bool is_valid() override {
        if (!io_.is_open()) return false;
        try {
            seq_ = 0;
            write_packet(std::string(1, '\x0e')); // COM_PING
            std::string p = read_packet();
            return !p.empty() && p[0] == '\0';
        } catch (const net::IoError &) {
            io_.close();
            return false;
        }
    }
    void close() override {
        if (!io_.is_open()) return;
        try {
            seq_ = 0;
            write_packet(std::string(1, '\x01')); // COM_QUIT
        } catch (const net::IoError &) {
        }
        io_.close();
    }
    bool is_closed() const override { return !io_.is_open(); }
    std::string product_name() const override { return "MySQL"; }
    std::string product_version() const override { return server_version_; }

private:
    enum : std::uint32_t {
        CLIENT_LONG_PASSWORD = 0x1,
        CLIENT_FOUND_ROWS = 0x2,
        CLIENT_LONG_FLAG = 0x4,
        CLIENT_CONNECT_WITH_DB = 0x8,
        CLIENT_PROTOCOL_41 = 0x200,
        CLIENT_TRANSACTIONS = 0x2000,
        CLIENT_SECURE_CONNECTION = 0x8000,
        CLIENT_MULTI_RESULTS = 0x20000,
        CLIENT_PLUGIN_AUTH = 0x80000,
        CLIENT_PLUGIN_AUTH_LENENC_CLIENT_DATA = 0x200000,
        CLIENT_DEPRECATE_EOF = 0x1000000,
    };

    // ---- Packets ------------------------------------------------------------

    void write_packet(const std::string &payload) {
        std::size_t off = 0;
        for (;;) {
            std::size_t n = std::min<std::size_t>(payload.size() - off, 0xffffff);
            std::string hdr;
            hdr += static_cast<char>(n & 0xff);
            hdr += static_cast<char>((n >> 8) & 0xff);
            hdr += static_cast<char>((n >> 16) & 0xff);
            hdr += static_cast<char>(seq_++);
            io_.write_all(hdr + payload.substr(off, n));
            off += n;
            if (n < 0xffffff) return; // a full-size packet is followed by another, maybe empty
        }
    }

    std::string read_packet() {
        std::string out;
        for (;;) {
            unsigned char h[4];
            io_.read_exact(h, 4);
            std::size_t n = h[0] | (std::size_t(h[1]) << 8) | (std::size_t(h[2]) << 16);
            seq_ = static_cast<std::uint8_t>(h[3] + 1);
            out += io_.read_exact(n);
            if (n < 0xffffff) return out;
        }
    }

    struct Reader {
        const std::string &b;
        std::size_t p = 0;
        void need(std::size_t n) const {
            if (p + n > b.size()) throw net::IoError("malformed packet from the server");
        }
        std::uint64_t le(int n) {
            need(static_cast<std::size_t>(n));
            std::uint64_t v = 0;
            for (int i = 0; i < n; ++i) v |= std::uint64_t(static_cast<unsigned char>(b[p + i])) << (8 * i);
            p += static_cast<std::size_t>(n);
            return v;
        }
        std::uint8_t u8() { return static_cast<std::uint8_t>(le(1)); }
        std::uint64_t lenenc() {
            std::uint8_t f = u8();
            if (f < 0xfb) return f;
            if (f == 0xfc) return le(2);
            if (f == 0xfd) return le(3);
            if (f == 0xfe) return le(8);
            throw net::IoError("malformed length in packet");
        }
        std::string take(std::size_t n) {
            need(n);
            std::string s = b.substr(p, n);
            p += n;
            return s;
        }
        std::string lenenc_str() { return take(static_cast<std::size_t>(lenenc())); }
        std::string cstr() {
            std::size_t z = b.find('\0', p);
            if (z == std::string::npos) z = b.size();
            std::string s = b.substr(p, z - p);
            p = z < b.size() ? z + 1 : z;
            return s;
        }
        std::string rest() {
            std::string s = b.substr(p);
            p = b.size();
            return s;
        }
        bool done() const { return p >= b.size(); }
    };

    static void put_le(std::string &out, std::uint64_t v, int n) {
        for (int i = 0; i < n; ++i) out += static_cast<char>((v >> (8 * i)) & 0xff);
    }
    static void put_lenenc(std::string &out, std::uint64_t v) {
        if (v < 0xfb) {
            out += static_cast<char>(v);
        } else if (v < 0x10000) {
            out += '\xfc';
            put_le(out, v, 2);
        } else if (v < 0x1000000) {
            out += '\xfd';
            put_le(out, v, 3);
        } else {
            out += '\xfe';
            put_le(out, v, 8);
        }
    }

    // ERR packet: 0xff, code, '#', SQLState, message.
    static SQLException error_from(const std::string &p) {
        Reader r{p};
        r.u8();
        int code = static_cast<int>(r.le(2));
        std::string state = "HY000";
        if (!r.done() && p[r.p] == '#') {
            r.p++;
            state = r.take(5);
        }
        return SQLException(r.rest(), state, code);
    }

    // ---- Handshake --------------------------------------------------------------

    void handshake(const std::string &database) {
        seq_ = 0;
        std::string hs = read_packet();
        if (!hs.empty() && static_cast<unsigned char>(hs[0]) == 0xff) {
            SQLException e = error_from(hs);
            io_.close();
            throw e;
        }
        Reader r{hs};
        if (r.u8() != 10) throw SQLException("Unsupported MySQL protocol version", "08001");
        server_version_ = r.cstr();
        r.le(4); // connection id
        std::string scramble = r.take(8);
        r.u8(); // filler
        std::uint32_t caps = static_cast<std::uint32_t>(r.le(2));
        std::string plugin = "mysql_native_password";
        if (!r.done()) {
            r.u8(); // charset
            status_ = static_cast<std::uint16_t>(r.le(2));
            caps |= static_cast<std::uint32_t>(r.le(2)) << 16;
            std::size_t auth_len = r.u8();
            r.take(10);
            if (caps & CLIENT_SECURE_CONNECTION) {
                std::size_t n = std::max<std::size_t>(13, auth_len > 8 ? auth_len - 8 : 0);
                std::string part2 = r.take(std::min(n, hs.size() - r.p));
                if (!part2.empty() && part2.back() == '\0') part2.pop_back();
                scramble += part2;
            }
            if (caps & CLIENT_PLUGIN_AUTH) plugin = r.cstr();
        }
        if (!(caps & CLIENT_PROTOCOL_41)) throw SQLException("The server is too old (protocol 4.1 required)", "08001");

        std::uint32_t mine = CLIENT_LONG_PASSWORD | CLIENT_FOUND_ROWS | CLIENT_LONG_FLAG | CLIENT_PROTOCOL_41 |
                             CLIENT_TRANSACTIONS | CLIENT_SECURE_CONNECTION | CLIENT_MULTI_RESULTS |
                             CLIENT_PLUGIN_AUTH | CLIENT_PLUGIN_AUTH_LENENC_CLIENT_DATA | CLIENT_DEPRECATE_EOF;
        if (!database.empty()) mine |= CLIENT_CONNECT_WITH_DB;
        caps_ = mine & caps;

        std::string auth = scramble_for(plugin, scramble);
        std::string resp;
        put_le(resp, caps_, 4);
        put_le(resp, 0x1000000, 4); // max packet size: 16 MB
        resp += static_cast<char>(45); // utf8mb4_general_ci
        resp += std::string(23, '\0');
        resp += user_;
        resp += '\0';
        if (caps_ & CLIENT_PLUGIN_AUTH_LENENC_CLIENT_DATA) {
            put_lenenc(resp, auth.size());
        } else {
            resp += static_cast<char>(auth.size());
        }
        resp += auth;
        if (caps_ & CLIENT_CONNECT_WITH_DB) {
            resp += database;
            resp += '\0';
        }
        if (caps_ & CLIENT_PLUGIN_AUTH) {
            resp += plugin;
            resp += '\0';
        }
        write_packet(resp);
        authenticate(plugin, scramble);
    }

    std::string scramble_for(const std::string &plugin, const std::string &scramble) {
        if (password_.empty()) return "";
        if (plugin == "mysql_native_password") {
            // SHA1(password) XOR SHA1(scramble + SHA1(SHA1(password)))
            crypto::Bytes h1 = crypto::sha1(password_);
            return crypto::xor_bytes(h1, crypto::sha1(scramble.substr(0, 20) + crypto::sha1(h1)));
        }
        if (plugin == "caching_sha2_password") {
            // SHA256(password) XOR SHA256(SHA256(SHA256(password)) + scramble)
            crypto::Bytes h1 = crypto::sha256(password_);
            return crypto::xor_bytes(h1, crypto::sha256(crypto::sha256(h1) + scramble.substr(0, 20)));
        }
        throw SQLException("Unable to load authentication plugin '" + plugin + "'.", "08004");
    }

    // The packets after HandshakeResponse: OK, ERR, AuthSwitchRequest, or
    // caching_sha2_password's AuthMoreData.
    void authenticate(std::string plugin, std::string scramble) {
        for (;;) {
            std::string p = read_packet();
            if (p.empty()) throw net::IoError("empty packet during authentication");
            unsigned char h = static_cast<unsigned char>(p[0]);
            if (h == 0x00) {
                read_ok(p, nullptr);
                return;
            }
            if (h == 0xff) {
                SQLException e = error_from(p);
                io_.close();
                throw e;
            }
            if (h == 0xfe) { // AuthSwitchRequest
                Reader r{p};
                r.u8();
                plugin = r.cstr();
                scramble = r.rest();
                if (!scramble.empty() && scramble.back() == '\0') scramble.pop_back();
                write_packet(scramble_for(plugin, scramble));
                continue;
            }
            if (h == 0x01 && plugin == "caching_sha2_password" && p.size() >= 2) {
                if (p[1] == 0x03) continue; // fast auth succeeded; an OK packet follows
                if (p[1] == 0x04) {         // full authentication
                    std::string pem;
                    if (!key_file_.empty()) {
                        std::ifstream f(key_file_, std::ios::binary);
                        std::stringstream ss;
                        ss << f.rdbuf();
                        pem = ss.str();
                        if (pem.empty())
                            throw SQLException("Unable to read public key " + key_file_, "08001");
                    } else if (allow_key_retrieval_) {
                        write_packet(std::string(1, '\x02')); // request the public key
                        std::string k = read_packet();
                        if (k.empty() || k[0] != '\x01') {
                            if (!k.empty() && static_cast<unsigned char>(k[0]) == 0xff) throw error_from(k);
                            throw net::IoError("unexpected reply to the public key request");
                        }
                        pem = k.substr(1);
                    } else {
                        throw SQLException("Public Key Retrieval is not allowed", "08001");
                    }
                    std::string pw = password_ + '\0';
                    crypto::Bytes plain = crypto::xor_bytes(pw, scramble.substr(0, 20));
                    try {
                        write_packet(crypto::rsa_oaep_sha1_encrypt(crypto::parse_pem_public_key(pem), plain));
                    } catch (const std::runtime_error &e) {
                        throw SQLException(std::string("Unable to encrypt the password: ") + e.what(), "08001");
                    }
                    continue;
                }
            }
            throw net::IoError("unexpected packet during authentication");
        }
    }

    // ---- Results ----------------------------------------------------------------

    struct ColumnDef {
        std::uint8_t type;
        std::uint16_t flags, charset;
        std::uint32_t length;
    };

    void read_ok(const std::string &p, Result *r) {
        Reader rd{p};
        rd.u8();
        std::uint64_t affected = rd.lenenc();
        std::uint64_t insert_id = rd.lenenc();
        status_ = static_cast<std::uint16_t>(rd.le(2));
        if (r) {
            r->update_count = static_cast<std::int64_t>(affected);
            if (insert_id > 0) r->generated_key = static_cast<std::int64_t>(insert_id);
        }
    }

    static bool is_eof(const std::string &p) { return !p.empty() && static_cast<unsigned char>(p[0]) == 0xfe && p.size() < 0xffffff; }

    Result read_results() {
        Result last;
        std::optional<SQLException> error;
        for (;;) {
            Result cur;
            std::string p = read_packet();
            unsigned char h = p.empty() ? 0 : static_cast<unsigned char>(p[0]);
            if (h == 0x00) {
                read_ok(p, &cur);
            } else if (h == 0xff) {
                error = error_from(p);
                status_ &= static_cast<std::uint16_t>(~0x0008);
            } else if (h == 0xfb) {
                throw SQLException("LOAD DATA LOCAL INFILE is not supported", "0A000");
            } else {
                read_result_set(p, cur);
            }
            last = std::move(cur);
            if (!(status_ & 0x0008)) break; // SERVER_MORE_RESULTS_EXISTS
        }
        if (error) throw *error;
        return last;
    }

    void read_result_set(const std::string &first, Result &r) {
        Reader cr{first};
        std::uint64_t n = cr.lenenc();
        std::vector<ColumnDef> defs;
        for (std::uint64_t i = 0; i < n; ++i) {
            std::string p = read_packet();
            Reader d{p};
            d.lenenc_str(); // catalog
            d.lenenc_str(); // schema
            d.lenenc_str(); // table
            d.lenenc_str(); // org_table
            std::string name = d.lenenc_str();
            d.lenenc_str(); // org_name
            d.lenenc();     // length of fixed fields (0x0c)
            ColumnDef c;
            c.charset = static_cast<std::uint16_t>(d.le(2));
            c.length = static_cast<std::uint32_t>(d.le(4));
            c.type = d.u8();
            c.flags = static_cast<std::uint16_t>(d.le(2));
            defs.push_back(c);
            r.columns.push_back({name, type_name(c)});
        }
        if (!(caps_ & CLIENT_DEPRECATE_EOF)) {
            std::string eof = read_packet();
            if (!is_eof(eof)) throw net::IoError("expected EOF after column definitions");
        }
        for (;;) {
            std::string p = read_packet();
            unsigned char h = p.empty() ? 0 : static_cast<unsigned char>(p[0]);
            if (h == 0xff) throw error_from(p);
            if (is_eof(p)) {
                if (caps_ & CLIENT_DEPRECATE_EOF) {
                    read_ok(p, nullptr); // OK packet with the 0xfe header
                } else {
                    Reader e{p};
                    e.u8();
                    e.le(2); // warnings
                    status_ = static_cast<std::uint16_t>(e.le(2));
                }
                return;
            }
            Reader rr{p};
            Row row;
            row.reserve(defs.size());
            for (const ColumnDef &c : defs) {
                if (static_cast<unsigned char>(p[rr.p]) == 0xfb) {
                    rr.p++;
                    row.emplace_back();
                } else {
                    row.push_back(decode(c, rr.lenenc_str()));
                }
            }
            r.rows.push_back(std::move(row));
        }
    }

    static bool is_binary(const ColumnDef &c) { return c.charset == 63; }

    static std::string type_name(const ColumnDef &c) {
        bool unsig = c.flags & 0x20;
        std::string t;
        switch (c.type) {
        case 0: case 246: t = "DECIMAL"; break;
        case 1: t = c.length == 1 ? "BIT" : "TINYINT"; break;
        case 2: t = "SMALLINT"; break;
        case 3: t = "INT"; break;
        case 4: t = "FLOAT"; break;
        case 5: t = "DOUBLE"; break;
        case 6: t = "NULL"; break;
        case 7: t = "TIMESTAMP"; break;
        case 8: t = "BIGINT"; break;
        case 9: t = "MEDIUMINT"; break;
        case 10: t = "DATE"; break;
        case 11: t = "TIME"; break;
        case 12: t = "DATETIME"; break;
        case 13: t = "YEAR"; break;
        case 15: case 253: t = is_binary(c) ? "VARBINARY" : "VARCHAR"; break;
        case 16: t = "BIT"; break;
        case 245: t = "JSON"; break;
        case 247: t = "ENUM"; break;
        case 248: t = "SET"; break;
        case 249: case 250: case 251: case 252: t = is_binary(c) ? "BLOB" : "TEXT"; break;
        case 254: t = (c.flags & 0x100) ? "ENUM" : (c.flags & 0x800) ? "SET" : is_binary(c) ? "BINARY" : "CHAR"; break;
        case 255: t = "GEOMETRY"; break;
        default: t = "UNKNOWN"; break;
        }
        if (unsig && (c.type == 1 || c.type == 2 || c.type == 3 || c.type == 8 || c.type == 9 || c.type == 4 ||
                      c.type == 5 || c.type == 0 || c.type == 246) && !(c.type == 1 && c.length == 1))
            t += " UNSIGNED";
        return t;
    }

    static SqlValue decode(const ColumnDef &c, std::string text) {
        switch (c.type) {
        case 1:
            if (c.length == 1) return SqlValue::of_bool(text != "0"); // tinyInt1isBit
            [[fallthrough]];
        case 2: case 3: case 9: case 13: return SqlValue::of_int(std::strtoll(text.c_str(), nullptr, 10));
        case 8: {
            std::int64_t v = 0;
            auto res = std::from_chars(text.data(), text.data() + text.size(), v);
            if (res.ec == std::errc() && res.ptr == text.data() + text.size()) return SqlValue::of_int(v);
            return SqlValue::of_text(std::move(text)); // BIGINT UNSIGNED above Long.MAX_VALUE
        }
        case 4: case 5: return SqlValue::of_double(SqlValue::of_text(std::move(text)).as_double());
        case 16:
            if (c.length == 1) return SqlValue::of_bool(!text.empty() && text[0] != '\0');
            return SqlValue::of_bytes(std::move(text));
        case 15: case 253: case 249: case 250: case 251: case 252: case 254:
            return is_binary(c) ? SqlValue::of_bytes(std::move(text)) : SqlValue::of_text(std::move(text));
        default: return SqlValue::of_text(std::move(text));
        }
    }

    // ---- Parameters -------------------------------------------------------------

    bool backslash_escapes() const { return !(status_ & 0x0200); } // SERVER_STATUS_NO_BACKSLASH_ESCAPES

    std::string literal(const SqlValue &v) const {
        switch (v.kind()) {
        case SqlValue::Kind::Null: return "NULL";
        case SqlValue::Kind::Int: return std::to_string(v.as_int());
        case SqlValue::Kind::Bool: return v.as_bool() ? "1" : "0";
        case SqlValue::Kind::Double: {
            double d = v.as_double();
            if (!std::isfinite(d))
                throw SQLException("'" + v.as_text() + "' is not a valid numeric or approximate numeric value", "S1009");
            char buf[32];
            auto r = std::to_chars(buf, buf + sizeof buf, d);
            return std::string(buf, r.ptr);
        }
        case SqlValue::Kind::Bytes: return "X'" + crypto::hex(v.raw()) + "'";
        case SqlValue::Kind::Text: break;
        }
        std::string out = "'";
        bool bs = backslash_escapes();
        for (char c : v.raw()) {
            if (!bs) {
                if (c == '\'') out += "''";
                else out += c;
                continue;
            }
            switch (c) {
            case '\0': out += "\\0"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\\': out += "\\\\"; break;
            case '\'': out += "\\'"; break;
            case '"': out += "\\\""; break;
            case '\x1a': out += "\\Z"; break;
            default: out += c;
            }
        }
        return out + "'";
    }

    std::string interpolate(const std::string &sql, const std::vector<SqlValue> &params) const {
        std::vector<std::size_t> marks = find_placeholders(sql, backslash_escapes(), false);
        check_param_count(marks.size(), params.size());
        std::string out;
        std::size_t last = 0;
        for (std::size_t i = 0; i < marks.size(); ++i) {
            out += sql.substr(last, marks[i] - last);
            out += literal(params[i]);
            last = marks[i] + 1;
        }
        return out + sql.substr(last);
    }

    net::Stream io_;
    std::string user_, password_, server_version_, key_file_;
    bool allow_key_retrieval_ = false;
    std::uint32_t caps_ = 0;
    std::uint16_t status_ = 0;
    std::uint8_t seq_ = 0;
};

} // namespace data
} // namespace coil
