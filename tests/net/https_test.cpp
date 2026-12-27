// The https client against `openssl s_server`: tests/net/https.sh starts the
// servers, with certificates made for each case, and names them here. Each is
// asked twice: by the client itself and through coil.web.RestClient.
//   https_test <url> <expected> ...   expected: part of the body or of the error
#include <coil/runtime.hpp>
#include <coil/web/client.hpp>

// What RestClient makes of the answer, or of the failure.
static std::string rest(const char *url) {
    try {
        auto client = coil::web::RestClient::create().get("create()");
        auto spec = client.get().get("get()").uri(coil::Nullable<coil::String>(coil::String(url))).get("uri()").retrieve();
        auto entity = spec.get("retrieve()").template toEntity<coil::String>(coil::Nullable<coil::lang::Class<coil::String>>());
        auto &answer = entity.get("toEntity()");
        return std::to_string(answer.getStatusCode().unchecked()) + " " + answer.getBody().get("getBody()");
    } catch (const std::exception &e) {
        return std::string("error: ") + e.what();
    }
}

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
        const std::string through = rest(argv[i]);
        ok = through.find(argv[i + 1]) != std::string::npos;
        failed += !ok;
        if (!ok) std::printf("FAILED through RestClient: %s: %s\n", argv[i], through.substr(0, 300).c_str());
    }
    return failed != 0;
}
