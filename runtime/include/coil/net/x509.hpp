// Server certificates: reading them (RFC 5280), checking a chain up to a
// trusted root, and matching the host name. For <coil/net/tls.hpp>.
//
// On Windows the system decides which chains it trusts; elsewhere the roots
// are the system's file of them. SSL_CERT_FILE names another file, as it
// does for OpenSSL.
#pragma once

#include <coil/net/socket.hpp>
#include <coil/security/keys.hpp>

#include <cstdlib>
#include <ctime>
#include <fstream>
#include <sstream>

#ifdef _WIN32
#include <wincrypt.h>
#endif

namespace coil {
namespace net {
namespace x509 {

namespace crypto = security::crypto;
using crypto::Bytes;
using crypto::detail::Der;

inline Bytes oid(const char *hex) {
    Bytes b;
    crypto::unhex(hex, b);
    return b;
}

// The next element with its tag and length.
inline Bytes whole(Der &d, unsigned char tag) {
    std::size_t from = d.p;
    d.take(tag);
    return d.b.substr(from, d.p - from);
}
inline bool more(const Der &d) { return d.p < d.b.size(); }
inline void skip(Der &d) { d.take(d.tag()); }

struct Key {
    int curve = 0; // 256, 384 or 521; 0: RSA
    crypto::RsaKey rsa;
    Bytes point;

    static Key read(const Bytes &info) { // what a SubjectPublicKeyInfo holds
        Key k;
        Der d{info};
        Bytes algorithm = d.take(0x30), bits = d.take(0x03);
        if (bits.empty() || bits[0] != '\0') throw std::runtime_error("bad public key");
        bits.erase(0, 1);
        Der a{algorithm};
        Bytes id = a.take(0x06);
        if (id == oid("2a864886f70d010101")) {
            k.rsa = security::detail::read_rsa_public(bits);
            std::size_t size = crypto::big::bits(k.rsa.n);
            if (size < 2048 || size > 8192 || k.rsa.e.size() > 4 || !crypto::Rsa::valid_public(k.rsa)) {
                throw std::runtime_error("unsupported RSA key");
            }
        } else if (id == oid("2a8648ce3d0201")) {
            Bytes curve = a.take(0x06);
            k.curve = curve == oid("2a8648ce3d030107") ? 256 : curve == oid("2b81040022") ? 384 : curve == oid("2b81040023") ? 521 : 0;
            k.point = bits;
            if (!k.curve || !crypto::Curve::of(k.curve).valid_public(bits)) throw std::runtime_error("unsupported EC key");
        } else {
            throw std::runtime_error("unsupported public key");
        }
        return k;
    }
    bool verify_ecdsa(int hash, const Bytes &text, const Bytes &der) const {
        if (!curve) return false;
        const crypto::Curve &c = crypto::Curve::of(curve);
        Bytes fixed;
        return security::detail::ecdsa_fixed(der, c.size(), fixed) && c.verify(point, hash, text, fixed);
    }
};

struct Certificate {
    Bytes der, tbs, signature_algorithm, signature, issuer, subject, spki;
    std::int64_t from = 0, until = 0; // seconds since 1970
    bool ca = false, has_usage = false, may_sign_certificates = false, server_auth = true, unknown_critical = false;
    int path_length = -1;
    std::vector<String> dns;
    std::vector<Bytes> ips;
    bool constrained = false; // name constraints: which host names it may vouch for
    std::vector<String> permitted, excluded;
    bool permitted_dns = false, constrained_ip = false;
    std::shared_ptr<Key> key; // null: of a kind that isn't supported

    static std::int64_t time(Der &d) {
        unsigned char tag = d.tag();
        Bytes t = d.take(tag);
        std::size_t year = tag == 0x17 ? 2 : 4;
        if ((tag != 0x17 && tag != 0x18) || t.size() != year + 11 || t.back() != 'Z') throw std::runtime_error("bad time");
        auto num = [&t](std::size_t at, std::size_t n) {
            int v = 0;
            for (std::size_t i = at; i < at + n; i++) {
                if (t[i] < '0' || t[i] > '9') throw std::runtime_error("bad time");
                v = v * 10 + (t[i] - '0');
            }
            return v;
        };
        int y = num(0, year), m = num(year, 2), day = num(year + 2, 2);
        if (year == 2) y += y < 50 ? 2000 : 1900;
        if (m < 1 || m > 12 || day < 1 || day > 31) throw std::runtime_error("bad time");
        // Days since 1970 (the civil calendar, from March).
        std::int64_t yy = y - (m <= 2), era = yy / 400, yoe = yy - era * 400;
        std::int64_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + day - 1;
        std::int64_t days = era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
        return days * 86400 + num(year + 4, 2) * 3600 + num(year + 6, 2) * 60 + num(year + 8, 2);
    }

    void names(const Bytes &general_names) {
        Der d{general_names};
        while (more(d)) {
            unsigned char tag = d.tag();
            Bytes v = d.take(tag);
            if (tag == 0x82) dns.push_back(v);
            if (tag == 0x87) ips.push_back(v);
        }
    }
    void constraints(const Bytes &body) {
        constrained = true;
        Der d{body};
        while (more(d)) {
            unsigned char which = d.tag();
            Bytes trees = d.take(which);
            Der list{trees};
            while (more(list)) {
                Bytes tree = list.take(0x30);
                Der one{tree};
                unsigned char tag = one.tag();
                Bytes base = one.take(tag);
                if (tag == 0x82 && which == 0xa0) permitted_dns = true, permitted.push_back(base);
                if (tag == 0x82 && which == 0xa1) excluded.push_back(base);
                if (tag == 0x87) constrained_ip = true;
            }
        }
    }
    void extension(const Bytes &id, bool critical, const Bytes &value) {
        Der d{value};
        if (id == oid("551d13")) { // basicConstraints
            Bytes seq = d.take(0x30);
            Der s{seq};
            if (more(s) && s.tag() == 0x01) ca = s.take(0x01) != Bytes(1, '\0');
            if (more(s)) {
                Bytes n = s.take(0x02);
                path_length = n.size() == 1 ? static_cast<unsigned char>(n[0]) : 0;
            }
        } else if (id == oid("551d0f")) { // keyUsage
            Bytes bits = d.take(0x03);
            has_usage = true;
            may_sign_certificates = bits.size() > 1 && (bits[1] & 0x04);
        } else if (id == oid("551d25")) { // extKeyUsage
            server_auth = false;
            Bytes list = d.take(0x30);
            Der l{list};
            while (more(l)) {
                Bytes use = l.take(0x06);
                server_auth = server_auth || use == oid("2b06010505070301") || use == oid("551d2500");
            }
        } else if (id == oid("551d11")) {
            names(d.take(0x30));
        } else if (id == oid("551d1e")) {
            constraints(d.take(0x30));
        } else if (critical && id != oid("551d20")) { // certificatePolicies: nothing here asks for one
            unknown_critical = true;
        }
    }

    static Certificate read(const Bytes &der) {
        Certificate c;
        c.der = der;
        Der all{der};
        Bytes body = all.take(0x30);
        if (more(all)) throw std::runtime_error("data after the certificate");
        Der d{body};
        c.tbs = whole(d, 0x30);
        c.signature_algorithm = d.take(0x30);
        c.signature = d.take(0x03);
        if (c.signature.empty() || c.signature[0] != '\0') throw std::runtime_error("bad signature");
        c.signature.erase(0, 1);
        Der outer{c.tbs};
        Bytes inner = outer.take(0x30);
        Der t{inner};
        if (t.tag() == 0xa0) skip(t); // version
        skip(t);                      // serialNumber
        if (t.take(0x30) != c.signature_algorithm) throw std::runtime_error("two signature algorithms");
        c.issuer = t.take(0x30);
        Bytes validity = t.take(0x30);
        Der v{validity};
        c.from = time(v);
        c.until = time(v);
        c.subject = t.take(0x30);
        c.spki = t.take(0x30);
        try {
            c.key = std::make_shared<Key>(Key::read(c.spki));
        } catch (const std::exception &) { // it can't be used, then
        }
        while (more(t)) {
            unsigned char tag = t.tag();
            Bytes part = t.take(tag);
            if (tag != 0xa3) continue;
            Der p{part};
            Bytes list = p.take(0x30);
            Der l{list};
            while (more(l)) {
                Bytes ext = l.take(0x30);
                Der e{ext};
                Bytes id = e.take(0x06);
                bool critical = false;
                if (e.tag() == 0x01) critical = e.take(0x01) != Bytes(1, '\0');
                c.extension(id, critical, e.take(0x04));
            }
        }
        return c;
    }

    bool signed_by(const Key &k) const {
        Der d{signature_algorithm};
        Bytes id = d.take(0x06);
        for (int i = 0; i < 3; i++) {
            const int hash = i == 0 ? 256 : i == 1 ? 384 : 512;
            static const char *const rsa[] = {"2a864886f70d01010b", "2a864886f70d01010c", "2a864886f70d01010d"};
            static const char *const ecdsa[] = {"2a8648ce3d040302", "2a8648ce3d040303", "2a8648ce3d040304"};
            if (id == oid(rsa[i])) return !k.curve && crypto::Rsa::verify_pkcs1(k.rsa, hash, tbs, signature);
            if (id == oid(ecdsa[i])) return k.verify_ecdsa(hash, tbs, signature);
        }
        return false; // SHA-1 and the like
    }
};

inline String lower(String s) {
    for (char &c : s) c = c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
    return s;
}
// An IP address's octets, or "" for a name.
inline Bytes ip_octets(const String &host) {
    unsigned char b[16];
    if (::inet_pton(AF_INET, host.c_str(), b) == 1) return Bytes(reinterpret_cast<char *>(b), 4);
    if (::inet_pton(AF_INET6, host.c_str(), b) == 1) return Bytes(reinterpret_cast<char *>(b), 16);
    return {};
}
inline bool names_host(const Certificate &c, const String &host) {
    Bytes ip = ip_octets(host);
    if (!ip.empty()) return std::find(c.ips.begin(), c.ips.end(), ip) != c.ips.end();
    String h = lower(host);
    if (!h.empty() && h.back() == '.') h.pop_back();
    for (const String &name : c.dns) {
        String n = lower(name);
        if (n == h) return true;
        // "*.example.com" stands for exactly one label.
        std::size_t dot = h.find('.');
        if (n.size() > 2 && n[0] == '*' && n[1] == '.' && n.find('.', 2) != String::npos && dot != String::npos && dot > 0 &&
            h.substr(dot) == n.substr(1)) {
            return true;
        }
    }
    return false;
}
// Whether a CA's name constraints let it vouch for this certificate's names.
inline bool within(const Certificate &ca, const Certificate &leaf) {
    if (!ca.constrained) return true;
    if (ca.constrained_ip && !leaf.ips.empty()) return false; // not worked out: refused
    auto under = [](const String &name, const String &base) {
        String n = lower(name), b = lower(base);
        if (!b.empty() && b[0] == '.') b.erase(0, 1);
        return b.empty() || n == b || (n.size() > b.size() && n.compare(n.size() - b.size(), b.size(), b) == 0 && n[n.size() - b.size() - 1] == '.');
    };
    for (const String &name : leaf.dns) {
        for (const String &base : ca.excluded) {
            if (under(name, base) || under(base, name.compare(0, 2, "*.") == 0 ? name.substr(2) : name)) return false;
        }
        bool ok = !ca.permitted_dns;
        for (const String &base : ca.permitted) ok = ok || under(name, base);
        if (!ok) return false;
    }
    return true;
}

inline std::vector<Certificate> read_pem(const String &text) {
    std::vector<Certificate> out;
    const String begin = "-----BEGIN CERTIFICATE-----", end = "-----END CERTIFICATE-----";
    for (std::size_t at = text.find(begin); at != String::npos; at = text.find(begin, at)) {
        at += begin.size();
        std::size_t to = text.find(end, at);
        if (to == String::npos) break;
        try {
            out.push_back(Certificate::read(crypto::unbase64(text.substr(at, to - at))));
        } catch (const std::exception &) { // one of a kind that isn't supported
        }
        at = to;
    }
    return out;
}

inline bool read_file(const String &path, String &out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    std::ostringstream s;
    s << in.rdbuf();
    out = s.str();
    return true;
}

// Checks a chain as the server sent it, its own certificate first. "" if it
// is trusted now for this host, else why not.
inline String check_chain(const std::vector<Certificate> &chain, const std::vector<Certificate> &roots, const String &host,
                          std::int64_t now) {
    const Certificate &leaf = chain.at(0);
    if (!names_host(leaf, host)) return "the certificate is not for '" + host + "'";
    if (now < leaf.from) return "the certificate is not valid yet";
    if (now > leaf.until) return "the certificate has expired";
    if (!leaf.server_auth || leaf.unknown_critical) return "the certificate is not for a server";
    for (const Certificate &r : roots) {
        if (r.der == leaf.der) return ""; // trusted itself
    }
    int budget = 200; // signatures to check at most
    struct Search {
        const std::vector<Certificate> &chain, &roots;
        std::int64_t now;
        int &budget;
        bool issues(const Certificate &ca, const Certificate &c, int below) const {
            return ca.subject == c.issuer && ca.key && ca.ca && (!ca.has_usage || ca.may_sign_certificates) &&
                   !ca.unknown_critical && ca.server_auth && (ca.path_length < 0 || below <= ca.path_length) &&
                   now >= ca.from && now <= ca.until && within(ca, chain[0]) && budget-- > 0 && c.signed_by(*ca.key);
        }
        bool up(const Certificate &c, int below) const { // below: CAs between c and the leaf, c included
            if (below > 8) return false;
            for (const Certificate &r : roots) {
                if (issues(r, c, below)) return true;
            }
            for (std::size_t i = 1; i < chain.size(); i++) {
                if (&chain[i] != &c && issues(chain[i], c, below) && up(chain[i], below + 1)) return true;
            }
            return false;
        }
    };
    if (Search{chain, roots, now, budget}.up(leaf, 0)) return "";
    return "the certificate is not signed by an authority that is trusted here";
}

#ifdef _WIN32
// Windows' own check: it knows the user's roots, and fetches missing ones.
inline String check_with_windows(const std::vector<Certificate> &chain, const String &host) {
    static HMODULE dll = ::LoadLibraryExA("crypt32.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    auto find = [](const char *name) { return dll ? reinterpret_cast<void *>(::GetProcAddress(dll, name)) : nullptr; };
    static auto open = reinterpret_cast<decltype(&::CertOpenStore)>(find("CertOpenStore"));
    static auto add = reinterpret_cast<decltype(&::CertAddEncodedCertificateToStore)>(find("CertAddEncodedCertificateToStore"));
    static auto get = reinterpret_cast<decltype(&::CertGetCertificateChain)>(find("CertGetCertificateChain"));
    static auto verify = reinterpret_cast<decltype(&::CertVerifyCertificateChainPolicy)>(find("CertVerifyCertificateChainPolicy"));
    static auto free_chain = reinterpret_cast<decltype(&::CertFreeCertificateChain)>(find("CertFreeCertificateChain"));
    static auto free_cert = reinterpret_cast<decltype(&::CertFreeCertificateContext)>(find("CertFreeCertificateContext"));
    static auto close = reinterpret_cast<decltype(&::CertCloseStore)>(find("CertCloseStore"));
    if (!open || !add || !get || !verify || !free_chain || !free_cert || !close) return "crypt32.dll cannot be used";
    struct Cleanup {
        HCERTSTORE store = nullptr;
        PCCERT_CONTEXT leaf = nullptr;
        PCCERT_CHAIN_CONTEXT chain = nullptr;
        ~Cleanup() {
            if (chain) free_chain(chain);
            if (leaf) free_cert(leaf);
            if (store) close(store, 0);
        }
    } c;
    c.store = open(CERT_STORE_PROV_MEMORY, 0, 0, 0, nullptr);
    if (!c.store) return "the certificate cannot be checked";
    for (std::size_t i = 0; i < chain.size(); i++) {
        BOOL ok = add(c.store, X509_ASN_ENCODING, reinterpret_cast<const BYTE *>(chain[i].der.data()),
                      static_cast<DWORD>(chain[i].der.size()), CERT_STORE_ADD_ALWAYS, i ? nullptr : &c.leaf);
        if (!ok && i == 0) return "the certificate cannot be read";
    }
    char server_auth[] = "1.3.6.1.5.5.7.3.1";
    LPSTR uses[] = {server_auth};
    CERT_CHAIN_PARA para{};
    para.cbSize = sizeof para;
    para.RequestedUsage.dwType = USAGE_MATCH_TYPE_AND;
    para.RequestedUsage.Usage.cUsageIdentifier = 1;
    para.RequestedUsage.Usage.rgpszUsageIdentifier = uses;
    if (!get(nullptr, c.leaf, nullptr, c.store, &para, 0, nullptr, &c.chain)) return "the certificate cannot be checked";
    std::wstring name(host.begin(), host.end());
    HTTPSPolicyCallbackData ssl{};
    ssl.cbStruct = sizeof ssl;
    ssl.dwAuthType = AUTHTYPE_SERVER;
    ssl.pwszServerName = &name[0];
    CERT_CHAIN_POLICY_PARA policy{};
    policy.cbSize = sizeof policy;
    policy.pvExtraPolicyPara = &ssl;
    CERT_CHAIN_POLICY_STATUS status{};
    status.cbSize = sizeof status;
    if (!verify(CERT_CHAIN_POLICY_SSL, c.chain, &policy, &status)) return "the certificate cannot be checked";
    switch (static_cast<HRESULT>(status.dwError)) {
    case S_OK: return "";
    case CERT_E_CN_NO_MATCH: return "the certificate is not for '" + host + "'";
    case CERT_E_EXPIRED: return "the certificate has expired, or is not valid yet";
    case CERT_E_UNTRUSTEDROOT:
    case CERT_E_CHAINING: return "the certificate is not signed by an authority that is trusted here";
    default: return "the certificate is not trusted (error " + crypto::hex(crypto::big::to_bytes({status.dwError}, 4)) + ")";
    }
}
#endif

// "" if the server's certificates are good for this host, else why not.
inline String check(const std::vector<Certificate> &chain, const String &host) {
    static const std::pair<bool, std::vector<Certificate>> roots = [] {
        std::pair<bool, std::vector<Certificate>> r;
        String text;
        const char *file = std::getenv("SSL_CERT_FILE");
        if (file && *file) {
            r.first = read_file(file, text);
        } else {
#ifndef _WIN32
            for (const char *f : {"/etc/ssl/certs/ca-certificates.crt", "/etc/pki/tls/certs/ca-bundle.crt", "/etc/ssl/ca-bundle.pem",
                                  "/etc/ssl/cert.pem", "/etc/pki/ca-trust/extracted/pem/tls-ca-bundle.pem"}) {
                if ((r.first = read_file(f, text))) break;
            }
#endif
        }
        r.second = read_pem(text);
        return r;
    }();
#ifdef _WIN32
    const char *file = std::getenv("SSL_CERT_FILE");
    if (!file || !*file) return check_with_windows(chain, host);
#endif
    if (!roots.first) return "no file of trusted certificates was found; name one in SSL_CERT_FILE";
    return check_chain(chain, roots.second, host, static_cast<std::int64_t>(std::time(nullptr)));
}

} // namespace x509
} // namespace net
} // namespace coil
