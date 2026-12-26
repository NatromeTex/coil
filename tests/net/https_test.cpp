// The https client against `openssl s_server`: tests/net/https.sh starts the
// servers, with certificates made for each case, and names them here.
//   https_test <url> <expected> ...   expected: part of the body or of the error
#include <coil/runtime.hpp>
#include <coil/net/http_client.hpp>

int main(int argc, char **argv) {
    int failed = 0;
    for (int i = 1; i + 1 < argc; i += 2) {
        std::string got;
        try {
            coil::net::HttpReply r = coil::net::http("GET", argv[i], {{"Accept", "*/*"}}, "", 5000);
            got = std::to_string(r.status) + " " + r.body;
        } catch (const std::exception &e) {
            got = std::string("error: ") + e.what();
        }
        bool ok = got.find(argv[i + 1]) != std::string::npos;
        failed += !ok;
        std::printf("%s: %s: %s\n", ok ? "ok" : "FAILED", argv[i], ok ? argv[i + 1] : got.substr(0, 300).c_str());
    }
    return failed != 0;
}
