// A TLS 1.3 client (RFC 8446), for outgoing https requests. It has the
// cipher suite and key exchange that every TLS 1.3 server must know:
// TLS_AES_128_GCM_SHA256 with secp256r1. Servers that stop at TLS 1.2 are
// not supported.
#pragma once

#include <coil/net/x509.hpp>
#include <coil/security/aes.hpp>

namespace coil {
namespace net {

namespace tls {

using x509::Bytes;
namespace crypto = security::crypto;

inline Bytes u8(std::size_t v) { return Bytes(1, static_cast<char>(v & 0xff)); }
inline Bytes u16(std::size_t v) { return u8(v >> 8) + u8(v); }
inline Bytes u24(std::size_t v) { return u8(v >> 16) + u16(v); }
inline Bytes with8(const Bytes &b) { return u8(b.size()) + b; }
inline Bytes with16(const Bytes &b) { return u16(b.size()) + b; }
inline std::size_t number(const Bytes &b) {
    std::size_t v = 0;
    for (char c : b) v = v << 8 | static_cast<unsigned char>(c);
    return v;
}

// Reads the parts of a message; asking for more than there is throws.
struct Reader {
    Bytes b;
    std::size_t p = 0;
    bool more() const { return p < b.size(); }
    Bytes take(std::size_t n) {
        if (n > b.size() - p) throw IoError("TLS: a message is cut short");
        p += n;
        return b.substr(p - n, n);
    }
    std::size_t num(std::size_t octets) { return number(take(octets)); }
    Reader part(std::size_t octets) { return Reader{take(num(octets))}; } // with its length in front
};

inline Bytes hkdf_extract(const Bytes &salt, const Bytes &secret) { return crypto::hmac_sha256(salt, secret); }
inline Bytes expand_label(const Bytes &secret, const String &label, const Bytes &context, std::size_t n) {
    // One block is enough for everything that TLS_AES_128_GCM_SHA256 needs.
    return crypto::hmac_sha256(secret, u16(n) + with8("tls13 " + label) + with8(context) + '\x01').substr(0, n);
}

// One direction's keys.
struct Keys {
    Bytes secret, key, iv;
    std::uint64_t count = 0;
    Keys() = default;
    explicit Keys(Bytes s) : secret(std::move(s)), key(expand_label(secret, "key", "", 16)), iv(expand_label(secret, "iv", "", 12)) {}
    bool on() const { return !secret.empty(); }
    void update() { *this = Keys(expand_label(secret, "traffic upd", "", 32)); }
    crypto::AesGcm next() {
        Bytes nonce = iv;
        for (int i = 0; i < 8; i++) nonce[static_cast<std::size_t>(11 - i)] = static_cast<char>(nonce[static_cast<std::size_t>(11 - i)] ^ static_cast<char>(count >> (8 * i) & 0xff));
        ++count;
        return crypto::AesGcm(key, nonce);
    }
};

enum : std::size_t { ChangeCipherSpec = 20, Alert = 21, Handshake = 22, Data = 23 };

class Client {
public:
    // Takes over a connected stream. Throws IoError if the handshake fails or
    // the server's certificate isn't good for `host`.
    Client(Stream s, String host) : s_(std::move(s)), host_(std::move(host)) { handshake(); }
    const Stream &stream() const { return s_; }
    bool buffered() const { return !messages_.empty() || closed_; }

    void write(const Bytes &data) {
        for (std::size_t i = 0; i < data.size(); i += 16384) send_record(Data, data.substr(i, 16384));
    }
    // Some data, or "" when the server has closed the connection properly.
    Bytes read() {
        while (!closed_) {
            std::size_t type;
            Bytes body = record(type);
            if (type == Data) {
                if (!body.empty()) return body;
            } else if (type == Handshake) {
                messages_ += body;
                Bytes m;
                while (next_buffered(m)) after_handshake(m);
            }
        }
        return {};
    }
    void close() {
        try {
            if (s_.is_open()) send_record(Alert, Bytes("\x01\x00", 2)); // close_notify
        } catch (const std::exception &) { // it closed first
        }
        s_.close();
    }

private:
    [[noreturn]] void bad(const String &why) const { throw IoError("TLS: " + why + " (" + host_ + ")"); }

    void send_record(std::size_t type, const Bytes &body) {
        if (!tx_.on()) {
            s_.write_all(u8(type) + Bytes("\x03\x03", 2) + with16(body));
            return;
        }
        Bytes head = u8(Data) + Bytes("\x03\x03", 2) + u16(body.size() + 17);
        s_.write_all(head + tx_.next().encrypt(body + u8(type), head));
    }

    // The next record's content. Alerts end here.
    Bytes record(std::size_t &type) {
        for (;;) {
            Bytes head = s_.read_exact(5);
            type = number(head.substr(0, 1));
            std::size_t n = number(head.substr(3, 2));
            if (type < ChangeCipherSpec || type > Data || n > 16384 + 256) bad("the server does not speak TLS");
            Bytes body = s_.read_exact(n);
            if (type == ChangeCipherSpec) { // sent only for old middleboxes
                if (body != Bytes(1, '\x01') || done_) bad("unexpected ChangeCipherSpec");
                continue;
            }
            if (rx_.on()) {
                if (type != Data) bad("an unprotected record");
                Bytes plain;
                if (!rx_.next().decrypt(body, plain, head)) bad("a record is damaged");
                std::size_t end = plain.find_last_not_of('\0');
                if (end == Bytes::npos || end > 16384) bad("a record is malformed");
                type = static_cast<unsigned char>(plain[end]);
                body = plain.substr(0, end);
                if (type < Alert || type > Data) bad("a record is malformed");
            } else if (type == Data) {
                bad("unexpected data");
            }
            if (type == Alert) alert(body);
            if (type == Handshake && body.empty()) bad("a record is malformed");
            if (type == Data && !done_) bad("unexpected data");
            return body;
        }
    }
    void alert(const Bytes &body) {
        if (body.size() != 2) bad("a malformed alert");
        int code = static_cast<unsigned char>(body[1]);
        if (code == 0) {
            if (!done_) bad("the server closed the connection");
            closed_ = true;
            return;
        }
        if (!done_ && (code == 40 || code == 70)) {
            bad("the server refused the handshake (alert " + std::to_string(code) + "); it has to support TLS 1.3 with "
                "TLS_AES_128_GCM_SHA256 and secp256r1");
        }
        bad("the server sent alert " + std::to_string(code));
    }

    bool next_buffered(Bytes &m) {
        if (messages_.size() < 4) return false;
        std::size_t n = 4 + number(messages_.substr(1, 3));
        if (n > 256 * 1024) bad("a message is too long");
        if (messages_.size() < n) return false;
        m = messages_.substr(0, n);
        messages_.erase(0, n);
        return true;
    }
    // The next handshake message, header included, not yet in the transcript.
    Bytes message() {
        Bytes m;
        while (!next_buffered(m)) {
            std::size_t type;
            Bytes body = record(type);
            if (type != Handshake) bad("an unexpected record");
            messages_ += body;
        }
        return m;
    }
    Bytes message(int type, const char *name) {
        Bytes m = message();
        if (m[0] != static_cast<char>(type)) bad(String("expected ") + name);
        return m;
    }
    void send_message(int type, const Bytes &body) {
        Bytes m = u8(static_cast<std::size_t>(type)) + u24(body.size()) + body;
        transcript_ += m;
        send_record(Handshake, m);
    }
    Bytes hash() const { return crypto::sha256(transcript_); }
    Bytes derive(const Bytes &secret, const String &label) const { return expand_label(secret, label, hash(), 32); }
    // Keys change only between records.
    void change_rx(const Bytes &secret) {
        if (!messages_.empty()) bad("a message goes on after the keys changed");
        rx_ = Keys(secret);
    }

    static Bytes extension(std::size_t id, const Bytes &body) { return u16(id) + with16(body); }

    void handshake() {
        const crypto::Curve &curve = crypto::Curve::of(256);
        crypto::Curve::Pair pair = curve.generate();
        const Bytes session = crypto::random_bytes(32), group = u16(0x0017);
        Bytes algorithms;
        // ECDSA and RSA-PSS for the handshake; PKCS #1 only in certificates.
        for (std::size_t a : {0x0403, 0x0503, 0x0603, 0x0804, 0x0805, 0x0806, 0x0401, 0x0501, 0x0601}) algorithms += u16(a);
        Bytes ext;
        if (x509::ip_octets(host_).empty()) ext += extension(0, with16(u8(0) + with16(host_)));
        ext += extension(10, with16(group)) + extension(13, with16(algorithms)) + extension(16, with16(with8("http/1.1"))) +
               extension(43, with8(u16(0x0304))) + extension(51, with16(group + with16(pair.public_key)));
        send_message(1, u16(0x0303) + crypto::random_bytes(32) + with8(session) + with16(u16(0x1301)) + with8(u8(0)) + with16(ext));

        Bytes hello = message(2, "ServerHello");
        Bytes secret = curve.shared_secret(pair.private_key, server_hello(hello, session));
        if (secret.empty()) bad("a bad key share");
        transcript_ += hello;

        const Bytes zero(32, '\0');
        auto derived = [](const Bytes &s) { return expand_label(s, "derived", crypto::sha256(""), 32); };
        Bytes handshake_secret = hkdf_extract(derived(hkdf_extract(zero, zero)), secret);
        Bytes client = derive(handshake_secret, "c hs traffic"), server = derive(handshake_secret, "s hs traffic");
        change_rx(server);

        Bytes m = message(8, "EncryptedExtensions");
        encrypted_extensions(m);
        transcript_ += m;
        m = message();
        bool asked = m[0] == 13; // CertificateRequest: there is none to give
        Bytes context;
        if (asked) {
            Reader r{m.substr(4)};
            context = r.part(1).b;
            transcript_ += m;
            m = message();
        }
        if (m[0] != 11) bad("expected Certificate");
        std::vector<x509::Certificate> chain = certificates(m);
        transcript_ += m;
        m = message(15, "CertificateVerify");
        certificate_verify(m, chain[0]);
        transcript_ += m;
        m = message(20, "Finished");
        if (crypto::pqc::differ(m.substr(4), finished(server))) bad("the handshake was tampered with");
        transcript_ += m;
        String why = x509::check(chain, host_);
        if (!why.empty()) bad(why);

        Bytes master = hkdf_extract(derived(handshake_secret), zero);
        Bytes client_data = derive(master, "c ap traffic"), server_data = derive(master, "s ap traffic");
        change_rx(server_data);
        send_record(ChangeCipherSpec, Bytes(1, '\x01'));
        tx_ = Keys(client);
        if (asked) send_message(11, with8(context) + u24(0));
        send_message(20, finished(client));
        tx_ = Keys(client_data);
        transcript_.clear();
        done_ = true;
    }
    Bytes finished(const Bytes &secret) const { return crypto::hmac_sha256(expand_label(secret, "finished", "", 32), hash()); }

    // The server's half of the key exchange.
    Bytes server_hello(const Bytes &m, const Bytes &session) {
        static const Bytes retry = x509::oid("cf21ad74e59a6111be1d8c021e65b891c2a211167abb8c5e079e09e2c8a8339c");
        Reader r{m.substr(4)};
        r.take(2);
        if (r.take(32) == retry) bad("the server has to support secp256r1");
        Bytes echoed = r.part(1).b;
        std::size_t suite = r.num(2), compression = r.num(1);
        Reader ext = r.more() ? r.part(2) : Reader{""};
        if (r.more()) bad("a malformed ServerHello");
        std::size_t version = 0;
        Bytes share;
        while (ext.more()) {
            std::size_t id = ext.num(2);
            Reader e = ext.part(2);
            if (id == 43) {
                version = e.num(2);
            } else if (id == 51) {
                if (e.num(2) != 0x0017) bad("a key share that was not asked for");
                share = e.part(2).b;
            } else if (version == 0x0304) {
                bad("an extension that was not asked for");
            }
        }
        if (version != 0x0304) bad("the server does not support TLS 1.3");
        if (echoed != session || suite != 0x1301 || compression) bad("a malformed ServerHello");
        return share;
    }
    void encrypted_extensions(const Bytes &m) {
        Reader r{m.substr(4)};
        Reader ext = r.part(2);
        while (ext.more()) {
            std::size_t id = ext.num(2);
            Reader e = ext.part(2);
            if (id == 16) {
                Reader list = e.part(2);
                if (list.part(1).b != "http/1.1") bad("a protocol that was not asked for");
            } else if (id != 0 && id != 10) {
                bad("an extension that was not asked for");
            }
        }
    }
    std::vector<x509::Certificate> certificates(const Bytes &m) {
        Reader r{m.substr(4)};
        r.part(1);
        Reader list = r.part(3);
        std::vector<x509::Certificate> chain;
        while (list.more() && chain.size() < 10) {
            Bytes der = list.part(3).b;
            list.part(2); // extensions
            try {
                chain.push_back(x509::Certificate::read(der));
            } catch (const std::exception &e) {
                if (chain.empty()) bad(String("the certificate cannot be read: ") + e.what());
            }
        }
        if (chain.empty()) bad("the server has no certificate");
        if (!chain[0].key) bad("the certificate's key is of a kind that is not supported");
        return chain;
    }
    void certificate_verify(const Bytes &m, const x509::Certificate &c) {
        Reader r{m.substr(4)};
        std::size_t alg = r.num(2);
        Bytes sig = r.part(2).b;
        Bytes text = Bytes(64, ' ') + "TLS 1.3, server CertificateVerify" + '\0' + hash();
        const x509::Key &k = *c.key;
        bool ok = false;
        switch (alg) {
        case 0x0403: ok = k.curve == 256 && k.verify_ecdsa(256, text, sig); break;
        case 0x0503: ok = k.curve == 384 && k.verify_ecdsa(384, text, sig); break;
        case 0x0603: ok = k.curve == 521 && k.verify_ecdsa(512, text, sig); break;
        case 0x0804: ok = !k.curve && crypto::Rsa::verify_pss(k.rsa, 256, text, sig); break;
        case 0x0805: ok = !k.curve && crypto::Rsa::verify_pss(k.rsa, 384, text, sig); break;
        case 0x0806: ok = !k.curve && crypto::Rsa::verify_pss(k.rsa, 512, text, sig); break;
        default: break;
        }
        if (!ok) bad("the server does not have the certificate's private key");
    }
    void after_handshake(const Bytes &m) {
        if (m[0] == 4) return; // NewSessionTicket: sessions aren't resumed
        if (m[0] != 24 || m.size() != 5 || m[4] < 0 || m[4] > 1) bad("an unexpected message");
        if (!messages_.empty()) bad("a message goes on after the keys changed");
        rx_.update();
        if (m[4] == 1) {
            send_record(Handshake, Bytes("\x18\x00\x00\x01\x00", 5));
            tx_.update();
        }
    }

    Stream s_;
    String host_;
    Keys rx_, tx_;
    Bytes messages_, transcript_;
    bool done_ = false, closed_ = false;
};

} // namespace tls
} // namespace net
} // namespace coil
