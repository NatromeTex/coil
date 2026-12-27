// Kept connections of the HTTP client, against a server here that closes them
// when and as it is told to.
#include <coil/runtime.hpp>
#include <coil/net/http_client.hpp>

#include <atomic>

namespace net = coil::net;

static std::atomic<int> connections{0};

// The answer says which connection it is. /drop closes it after the answer;
// /hangup closes it without one, unless it is the connection's first request.
static void serve(net::socket_t s) {
    const int id = ++connections;
    net::Stream stream(s);
    std::string in;
    try {
        for (int n = 1;; n++) {
            std::size_t end;
            while ((end = in.find("\r\n\r\n")) == std::string::npos) {
                std::string got = stream.read_some();
                if (got.empty()) return;
                in += got;
            }
            const std::string head = in.substr(0, end);
            in.erase(0, end + 4);
            if (n > 1 && head.find(" /hangup") != std::string::npos) return;
            const std::string body = "connection " + std::to_string(id);
            stream.write_all("HTTP/1.1 200 OK\r\nContent-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body);
            if (head.find(" /drop") != std::string::npos) return;
        }
    } catch (const std::exception &) {
    }
}

int main() {
    net::socket_t listener = net::tcp_socket(AF_INET);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t len = sizeof a;
    if (::bind(listener, reinterpret_cast<sockaddr *>(&a), sizeof a) != 0 || ::listen(listener, 16) != 0 ||
        ::getsockname(listener, reinterpret_cast<sockaddr *>(&a), &len) != 0) {
        std::puts("cannot listen");
        return 1;
    }
    std::thread([listener] {
        for (;;) {
            net::socket_t s = ::accept(listener, nullptr, nullptr);
            if (s == net::invalid) return;
            std::thread(serve, s).detach();
        }
    }).detach();
    const std::string base = "http://127.0.0.1:" + std::to_string(ntohs(a.sin_port));

    int failed = 0;
    const auto expect = [&](const char *method, const char *path, const std::string &want) {
        std::string got;
        try {
            got = net::http(method, base + path, {}, "", 5000).body;
        } catch (const net::IoError &) {
            got = "error";
        }
        if (got == want) return;
        failed++;
        std::printf("FAILED: %s %s: %s, not %s\n", method, path, got.c_str(), want.c_str());
    };
    expect("GET", "/", "connection 1");
    expect("POST", "/", "connection 1"); // kept
    expect("GET", "/drop", "connection 1");
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    expect("POST", "/", "connection 2"); // seen to be closed before anything was sent
    expect("GET", "/hangup", "connection 3"); // closed on the request: sent again
    expect("PUT", "/hangup", "connection 4");
    expect("POST", "/hangup", "error"); // it may have been acted on
    expect("GET", "/", "connection 5");

    std::atomic<int> wrong{0};
    std::vector<std::thread> threads;
    for (int t = 0; t < 8; t++) {
        threads.emplace_back([&] {
            for (int i = 0; i < 50; i++) {
                try {
                    if (net::http("GET", base + "/", {}, "", 5000).status != 200) wrong++;
                } catch (const net::IoError &) {
                    wrong++;
                }
            }
        });
    }
    for (std::thread &t : threads) t.join();
    if (wrong.load() || connections.load() > 5 + 8) {
        failed++;
        std::printf("FAILED: in parallel: %d wrong, %d connections\n", wrong.load(), connections.load());
    }
    return failed != 0;
}
