// The multipart parser and the chunk decoder with their input split at every
// offset, which a test over TCP can't promise.
#include <coil/runtime.hpp>

using namespace coil::web::detail;
using coil::String;

// Gives `body` in pieces: up to each cut, and then `step` bytes at a time.
struct Pieces : BodySource {
    String body;
    std::size_t at = 0, cut, step;
    Pieces(String b, std::size_t c, std::size_t s) : body(std::move(b)), cut(c), step(s) {}
    std::size_t read(char *buf, std::size_t n) override {
        n = std::min({n, step, body.size() - at});
        if (at < cut) n = std::min(n, cut - at);
        std::memcpy(buf, body.data() + at, n);
        at += n;
        return n;
    }
    std::int64_t length() const override { return -1; }
};

static int failed = 0;
static void check(bool ok, const char *what, std::size_t cut, std::size_t step) {
    if (ok) return;
    if (++failed < 10) std::printf("FAILED: %s, cut at %zu, steps of %zu\n", what, cut, step);
}

static String content(const std::shared_ptr<Upload> &u) {
    String s(static_cast<std::size_t>(u->size), '\0');
    std::size_t at = 0;
    while (at < s.size()) at += u->read_at(at, &s[at], s.size() - at);
    return s;
}

int main() {
    const String tricky = "a\r\n--XyZq\r\n--Xy\r\n--XyZ-\r\n--XyZ \tz\r\n\r\n--\r--XyZ\n--XyZ\r\nXyZ\r";
    const String body = "preamble\r\n--XyZ\r\n"
                        "Content-Disposition: form-data; name=\"f\"; filename=\"t\"\r\n\r\n" + tricky +
                        "\r\n--XyZ  \r\n"
                        "Content-Disposition: form-data; name=\"v\"\r\n\r\n"
                        "\r\n--XyZ\r\n\r\nno headers\r\n--XyZ--\r\nepilogue";
    UploadLimits limits;
    for (std::int64_t threshold : {0, 10, 1000}) {
        limits.threshold = threshold; // in a file, both, or memory
        for (std::size_t step : {1, 2, 3, 7, 64, 100000}) {
            for (std::size_t cut = 0; cut <= body.size(); cut++) {
                Pieces source(body, cut, step);
                std::vector<std::shared_ptr<Upload>> parts;
                std::vector<std::pair<String, String>> params;
                try {
                    MultipartParser(source, limits, "multipart/form-data; boundary=XyZ").parse(parts, params);
                } catch (const std::exception &e) {
                    check(false, e.what(), cut, step);
                    continue;
                }
                check(parts.size() == 2 && content(parts[0]) == tricky && parts[1]->size == 0, "parts", cut, step);
                check(params.size() == 1 && params[0].first == "v" && params[0].second.empty(), "fields", cut, step);
                check(source.at == body.size(), "the epilogue is left", cut, step);
            }
        }
    }
    // Every end before the closing delimiter is an error.
    for (std::size_t end = 0; end < body.find("--XyZ--") + 7; end++) {
        Pieces source(body.substr(0, end), 0, 5);
        std::vector<std::shared_ptr<Upload>> parts;
        std::vector<std::pair<String, String>> params;
        int status = 0;
        try {
            MultipartParser(source, limits, "multipart/form-data; boundary=XyZ").parse(parts, params);
        } catch (const RequestError &e) {
            status = static_cast<int>(e.status);
        }
        check(status == 400, "a cut-off body passed", end, 5);
    }

    const String chunked = "3;a=b\r\nabc\r\n00A\r\ndefghijklm\r\n0\r\nX-Sum: 1\r\n\r\nNEXT";
    for (std::size_t cut = 0; cut <= chunked.size(); cut++) {
        BodyDecoder d = BodyDecoder::chunked();
        String got;
        std::size_t consumed = 0;
        for (const String &piece : {chunked.substr(0, cut), chunked.substr(cut)}) {
            std::size_t at = 0, used = 0, n = 0;
            char out[4];
            while (at < piece.size() && !d.done()) {
                check(d.feed(piece.data() + at, piece.size() - at, used, out, sizeof out, n), "chunk", cut, 4);
                got.append(out, n);
                at += used;
            }
            consumed += at;
        }
        check(d.done() && got == "abcdefghijklm" && consumed == chunked.size() - 4, "chunked", cut, 4);
    }
    for (const char *bad : {"x\r\n", "\r\n", "1\r\nab\r\n", "1\r\na\n\r", "-1\r\n", "10000000000000000\r\n"}) {
        BodyDecoder d = BodyDecoder::chunked();
        char out[64];
        std::size_t used, n;
        check(!d.feed(bad, std::strlen(bad), used, out, sizeof out, n), bad, 0, 0);
    }
    if (failed) std::printf("%d failed\n", failed);
    return failed != 0;
}
