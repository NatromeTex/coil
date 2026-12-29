// coil.ipc: services that talk over Unix domain sockets instead of TCP ports.
// An @IpcService application listens on one, and RestClient reaches it at
// ipc://<name>/<path>. Included by programs with an @IpcService.
#pragma once

#include <coil/boot/boot.hpp>
#include <coil/ipc/socket.hpp>

namespace coil {
namespace ipc {

// Generated code: the application's web server listens at ipc://name.
inline void serve(boot::Context &ctx, const char *name) {
    boot::detail::State &s = ctx.state();
    if (!s.test_props.empty()) return; // @CoilBootTest: its test client speaks TCP
    s.listener_url = String("ipc://") + name;
    s.listener = [n = String(name)](web::Server &server) {
        try {
            auto listening = detail::listen(n);
            server.listen_on(listening.first, listening.second);
        } catch (const net::IoError &e) {
            throw Panic(String("WebServerException: ") + e.what());
        }
    };
}

namespace detail {
// ipc:// URLs work in every program that has this header.
inline const bool connector_set = (net::local_connector() = &connect, true);
} // namespace detail

} // namespace ipc
} // namespace coil
