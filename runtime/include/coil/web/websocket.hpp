// coil.web.socket: Spring's WebSocket API over RFC 6455, on the server thread
// and the workers of <coil/web/web.hpp>. Included by programs that use it.
//
// The server thread reads frames and sends what is queued; callbacks run on
// workers, one at a time for each session, in order. An idle session holds no
// thread. A session's mutex guards its state; nothing calls a handler on the
// caller's stack, so send and close may be called with any lock held.
#pragma once

#include <coil/boot/boot.hpp>
#include <coil/security/crypto.hpp>

#include <atomic>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <deque>

namespace coil_user {
namespace coil {
namespace lang {
class Exception;
} // namespace lang
} // namespace coil
} // namespace coil_user

namespace coil {

template <>
struct is_poly<::coil_user::coil::lang::Exception> : std::true_type {};

namespace web {
namespace socket {
class WebSocketHandler;
class TextWebSocketHandler;
class SubProtocolCapable;
class HandshakeInterceptor;
class WebSocketConfigurer;
} // namespace socket
} // namespace web

template <>
struct is_poly<web::socket::WebSocketHandler> : std::true_type {};
template <>
struct is_poly<web::socket::TextWebSocketHandler> : std::true_type {};
template <>
struct is_poly<web::socket::SubProtocolCapable> : std::true_type {};
template <>
struct is_poly<web::socket::HandshakeInterceptor> : std::true_type {};
template <>
struct is_poly<web::socket::WebSocketConfigurer> : std::true_type {};

namespace web {
namespace socket {

class CloseStatus;
class TextMessage;
class PingMessage;
class PongMessage;
class WebSocketSession;
class WebSocketHandler;
class WebSocketAttributes;

namespace detail {

class Socket;

inline const Logger &socket_log() {
    static const Logger log("coil.web.socket.handler.ExceptionWebSocketHandlerDecorator");
    return log;
}

// How handlers are given exceptions, whose classes are the program's code: set
// by the generated code (see install()).
struct Errors {
    void (*transport)(WebSocketHandler &, const Nullable<WebSocketSession> &, const String &);
};
inline Errors &errors() {
    static Errors e{};
    return e;
}

struct Attributes {
    std::mutex m;
    std::vector<std::pair<String, Any>> items;
};

// A ConcurrentWebSocketSessionDecorator's limits; guarded by its socket.
struct Decorator {
    Int time_limit;
    std::size_t buffer_limit;
    bool drop;
    bool exceeded = false;
};

enum : std::uint8_t { op_continuation = 0, op_text = 1, op_binary = 2, op_close = 8, op_ping = 9, op_pong = 10 };

inline String encode_frame(std::uint8_t opcode, const String &payload) {
    String out(1, static_cast<char>(0x80 | opcode));
    std::size_t n = payload.size();
    if (n < 126) {
        out += static_cast<char>(n);
    } else if (n < 65536) {
        out += static_cast<char>(126);
        out += static_cast<char>(n >> 8);
        out += static_cast<char>(n & 0xFF);
    } else {
        out += static_cast<char>(127);
        for (int shift = 56; shift >= 0; shift -= 8) out += static_cast<char>((static_cast<std::uint64_t>(n) >> shift) & 0xFF);
    }
    return out + payload;
}

// UTF-8 as RFC 3629 has it, checked as it arrives.
struct Utf8 {
    int need = 0;
    unsigned char low = 0x80, high = 0xBF;

    bool feed(const char *p, std::size_t n) {
        for (std::size_t i = 0; i < n; i++) {
            auto c = static_cast<unsigned char>(p[i]);
            if (need) {
                if (c < low || c > high) return false;
                low = 0x80, high = 0xBF;
                need--;
            } else if (c >= 0x80) {
                if (c >= 0xC2 && c <= 0xDF) need = 1;
                else if (c >= 0xE0 && c <= 0xEF) need = 2, low = c == 0xE0 ? 0xA0 : 0x80, high = c == 0xED ? 0x9F : 0xBF;
                else if (c >= 0xF0 && c <= 0xF4) need = 3, low = c == 0xF0 ? 0x90 : 0x80, high = c == 0xF4 ? 0x8F : 0xBF;
                else return false;
            }
        }
        return true;
    }
    bool complete() const { return need == 0; }
};

// A close frame holds up to 123 bytes of reason: cut between characters.
inline String close_payload(Int code, const String &reason) {
    if (code == 1005 || code == 1006 || code == 1015) return String(); // never sent as such
    std::size_t n = std::min<std::size_t>(reason.size(), 123);
    while (n > 0 && n < reason.size() && (static_cast<unsigned char>(reason[n]) & 0xC0) == 0x80) n--;
    String out;
    out += static_cast<char>(code >> 8);
    out += static_cast<char>(code & 0xFF);
    return out + reason.substr(0, n);
}

class Socket final : public web::detail::Upgraded {
public:
    using Clock = std::chrono::steady_clock;
    static constexpr int send_seconds = 20;  // Tomcat's BLOCKING_SEND_TIMEOUT
    static constexpr int close_seconds = 30; // and DEFAULT_SESSION_CLOSE_TIMEOUT
    static constexpr int linger_seconds = 2;
    static constexpr std::size_t queued_messages = 64; // what may wait for the handler before reading stops

    // Set by the handshake, then constant.
    String id, uri, remote, protocol;
    std::vector<std::pair<String, String>> headers;
    Nullable<security::Principal> principal;
    std::shared_ptr<Attributes> attributes;
    Shared<WebSocketHandler> handler;
    std::atomic<Int> text_limit{8192};

    void start(net::socket_t fd, String input, std::shared_ptr<web::detail::UpgradeHost> host) override {
        std::lock_guard<std::mutex> lk(m_);
        this->fd = fd;
        net::set_opt(fd, IPPROTO_TCP, TCP_NODELAY, 1);
        host_ = std::move(host);
        in_ = std::move(input);
        push_locked({Event::Open, String(), 0});
    }

    int update(short got, Clock::time_point now) override {
        std::unique_lock<std::mutex> lk(m_);
        if (fd == net::invalid) return -1;
        if (!dead_ && (got & (POLLIN | POLLHUP | POLLERR)) && reading()) read_locked();
        if (!dead_) parse_locked();
        if (!running_ && !events_.empty()) schedule_locked(); // there was no thread for it
        if (!dead_ && eof_ && !paused_) {
            if (!peer_closed_ && !close_queued_) lost_locked("Connection closed without a close frame");
            if (!peer_closed_) dead_ = true;
        }
        if (!dead_) flush_locked();
        if (!dead_ && !out_.empty() && now - front_since_ > std::chrono::seconds(send_seconds)) {
            lost_locked("The client did not read for " + rt::str(Int(send_seconds)) + " seconds");
            dead_ = true;
        }
        if (!dead_ && close_queued_) {
            if (now > close_deadline_) {
                dead_ = true;
            } else if (out_.empty()) {
                if (failed_) { // so that the client reads the close frame, not a reset
                    if (!shut_) {
                        shut_ = true;
                        net::shutdown_send(fd);
                        close_deadline_ = std::min(close_deadline_, now + std::chrono::seconds(linger_seconds));
                    }
                } else if (peer_closed_) {
                    dead_ = true;
                }
            }
        }
        if (dead_) {
            close_locked();
            return -1;
        }
        return (reading() ? POLLIN : 0) | (out_.empty() ? 0 : POLLOUT);
    }

    void going_away() override {
        close(1001, String());
        std::lock_guard<std::mutex> lk(m_);
        close_deadline_ = std::min(close_deadline_, Clock::now() + std::chrono::seconds(linger_seconds));
    }

    void abort() override {
        std::lock_guard<std::mutex> lk(m_);
        if (!closed_) {
            closed_ = true;
            push_locked({Event::Closed, String(), 1001});
        }
        dead_ = true;
        close_locked();
    }

    bool open() {
        std::lock_guard<std::mutex> lk(m_);
        return !closed_ && !close_queued_ && !dead_;
    }

    // close(): afterConnectionClosed follows on a worker; what the client has
    // sent and no handler has had is dropped.
    void close(Int code, const String &reason) {
        std::lock_guard<std::mutex> lk(m_);
        close_session_locked(code, reason);
    }

    void send(std::uint8_t opcode, const String &payload, Decorator *d) {
        if (opcode != op_text && payload.size() > 125) {
            throw Panic("IllegalArgumentException: The payload of a ping or pong is at most 125 bytes");
        }
        String frame = encode_frame(opcode, payload);
        std::unique_lock<std::mutex> lk(m_);
        if (d && d->exceeded) return;
        if (closed_ || close_queued_ || dead_) {
            if (d && closed_here_) return; // Spring's decorator: a close is in progress
            if (dead_ && !close_queued_) io::fail("IOException", "Broken pipe");
            throw Panic("IllegalStateException: Message will not be sent because the WebSocket session has been closed");
        }
        if (fd == net::invalid) throw Panic("IllegalStateException: The connection is not established yet");
        auto now = Clock::now();
        if (d && !out_.empty()) {
            auto waited = std::chrono::duration_cast<std::chrono::milliseconds>(now - front_since_).count();
            if (waited > d->time_limit) {
                overflow_locked(*d, "Send time " + rt::str(Int(waited)) + " (ms) for session '" + id +
                                        "' exceeded the allowed limit " + rt::str(d->time_limit));
            }
        }
        if (out_.empty()) front_since_ = now;
        std::uint64_t seq = ++seq_;
        out_.push_back({std::move(frame), payload.size(), seq, d ? Frame::Droppable : Frame::Data});
        flush_locked();
        if (sent_ >= seq) return;
        if (dead_) {
            host_->changed(shared_from_this());
            io::fail("IOException", "Broken pipe");
        }
        if (d) {
            std::size_t queued = queued_bytes();
            if (queued > d->buffer_limit) {
                if (!d->drop) {
                    overflow_locked(*d, "Buffer size " + rt::str(Int(queued)) + " bytes for session '" + id +
                                            "' exceeds the allowed limit " + rt::str(Int(d->buffer_limit)));
                }
                for (std::size_t i = 1; i < out_.size() && queued > d->buffer_limit;) {
                    if (out_[i].kind != Frame::Droppable) {
                        i++;
                        continue;
                    }
                    queued -= out_[i].payload;
                    out_.erase(out_.begin() + static_cast<std::ptrdiff_t>(i));
                }
            }
            host_->changed(shared_from_this());
            return;
        }
        // A plain session: as Tomcat's blocking send.
        host_->changed(shared_from_this());
        bool in_time = cv_.wait_until(lk, now + std::chrono::seconds(send_seconds), [&] { return sent_ >= seq || dead_; });
        if (sent_ >= seq) return;
        if (!in_time) {
            lost_locked("The message could not be sent within " + rt::str(Int(send_seconds)) + " seconds");
            dead_ = true;
            host_->changed(shared_from_this());
            io::fail("IOException", "The message could not be sent within " + rt::str(Int(send_seconds)) + " seconds");
        }
        io::fail("IOException", "Broken pipe");
    }

    std::size_t buffer_size() {
        std::lock_guard<std::mutex> lk(m_);
        return queued_bytes();
    }
    Int since_send_started() {
        std::lock_guard<std::mutex> lk(m_);
        if (out_.empty()) return 0;
        return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - front_since_).count();
    }

private:
    struct Frame {
        enum Kind : std::uint8_t { Data, Droppable, Pong, Close };
        String bytes;
        std::size_t payload;
        std::uint64_t seq; // of Data and Droppable; else 0
        Kind kind;
    };
    struct Event {
        enum Kind : std::uint8_t { Open, Text, Binary, Pong, PeerClose, Fail, Lost, Closed };
        Kind kind;
        String text; // a message, or a reason
        Int code;
    };

    bool reading() const { return !peer_closed_ && !paused_ && !eof_; }

    std::size_t queued_bytes() const { // behind the one being sent
        std::size_t n = 0;
        for (std::size_t i = 1; i < out_.size(); i++) {
            if (out_[i].seq) n += out_[i].payload;
        }
        return n;
    }

    void close_locked() {
        net::close(fd);
        fd = net::invalid;
        std::deque<Frame>().swap(out_);
        String().swap(in_);
        cv_.notify_all();
    }

    [[noreturn]] void overflow_locked(Decorator &d, const String &why) {
        d.exceeded = true;
        static const Logger log("coil.web.socket.handler.ConcurrentWebSocketSessionDecorator");
        log.warn("{}", why);
        for (std::size_t i = out_.size(); i-- > 1;) {
            if (out_[i].kind == Frame::Droppable) out_.erase(out_.begin() + static_cast<std::ptrdiff_t>(i));
        }
        close_session_locked(4500, String()); // CloseStatus.SESSION_NOT_RELIABLE
        // Its client doesn't read: don't wait for a reply.
        close_deadline_ = std::min(close_deadline_, Clock::now() + std::chrono::seconds(linger_seconds));
        throw Panic("SessionLimitExceededException: " + why);
    }

    void close_session_locked(Int code, const String &reason) {
        if (closed_ || close_queued_ || dead_) return;
        // Drop what hasn't reached the handler, but not that it was opened.
        for (std::size_t i = events_.size(); i-- > 0;) {
            if (events_[i].kind == Event::Open) continue;
            forget_locked(events_[i]);
            events_.erase(events_.begin() + static_cast<std::ptrdiff_t>(i));
        }
        paused_ = false;
        discard_ = true;
        closed_here_ = true;
        send_close_locked(close_payload(code, reason));
        closed_ = true;
        push_locked({Event::Closed, reason, code});
        if (host_) host_->changed(shared_from_this());
    }

    void send_close_locked(const String &payload) {
        if (close_queued_ || dead_ || fd == net::invalid) return;
        close_queued_ = true;
        close_deadline_ = Clock::now() + std::chrono::seconds(close_seconds);
        if (out_.empty()) front_since_ = Clock::now();
        out_.push_back({encode_frame(op_close, payload), 0, 0, Frame::Close});
        flush_locked();
    }

    void send_pong_locked(const String &payload) {
        if (close_queued_) return;
        String frame = encode_frame(op_pong, payload);
        for (std::size_t i = front_sent_ ? 1 : 0; i < out_.size(); i++) {
            if (out_[i].kind == Frame::Pong) { // only the latest ping needs an answer
                out_[i].bytes = std::move(frame);
                return;
            }
        }
        if (out_.empty()) front_since_ = Clock::now();
        out_.insert(out_.begin() + (front_sent_ ? 1 : 0), {std::move(frame), 0, 0, Frame::Pong});
    }

    void flush_locked() {
        while (!out_.empty() && !dead_ && fd != net::invalid) {
            Frame &f = out_.front();
            auto n = net::send(fd, f.bytes.data() + front_sent_, f.bytes.size() - front_sent_);
            if (n > 0) {
                front_sent_ += static_cast<std::size_t>(n);
                if (front_sent_ < f.bytes.size()) continue;
                if (f.seq) sent_ = f.seq;
                out_.pop_front();
                front_sent_ = 0;
                front_since_ = Clock::now();
                cv_.notify_all();
            } else if (n < 0 && net::would_block(net::last_error())) {
                return;
            } else {
                if (!close_queued_) lost_locked("Connection reset");
                dead_ = true;
                cv_.notify_all();
                if (host_) host_->changed(shared_from_this());
            }
        }
    }

    void read_locked() {
        char buf[16 * 1024];
        for (int i = 0; i < 4; i++) {
            auto n = net::recv(fd, buf, sizeof buf);
            if (n > 0) {
                if (!failed_) in_.append(buf, static_cast<std::size_t>(n));
                if (static_cast<std::size_t>(n) < sizeof buf) return;
                parse_locked();
                if (dead_ || !reading()) return;
            } else if (n == 0) {
                eof_ = true;
                return;
            } else {
                if (!net::would_block(net::last_error())) {
                    if (!close_queued_ && !peer_closed_) lost_locked("Connection reset");
                    dead_ = true;
                }
                return;
            }
        }
    }

    // The connection broke: handleTransportError, then CloseStatus 1006.
    void lost_locked(const String &why) {
        if (terminal_ || closed_) return;
        terminal_ = true;
        push_locked({Event::Lost, why, 1006});
    }

    // The client broke the protocol (Tomcat's messages).
    void fail_locked(Int code, const String &why) {
        failed_ = true;
        String().swap(in_);
        String().swap(message_);
        paused_ = false;
        if (terminal_ || closed_) return;
        terminal_ = true;
        push_locked({Event::Fail, why, code});
    }

    void parse_locked() {
        std::size_t at = 0;
        while (!paused_ && !peer_closed_ && !failed_ && at < in_.size()) {
            std::size_t have = in_.size() - at;
            if (skip_) {
                std::size_t n = static_cast<std::size_t>(std::min<std::uint64_t>(skip_, have));
                at += n;
                skip_ -= n;
                continue;
            }
            if (have < 2) break;
            auto b0 = static_cast<unsigned char>(in_[at]), b1 = static_cast<unsigned char>(in_[at + 1]);
            bool fin = b0 & 0x80, control = b0 & 0x08;
            std::uint8_t op = b0 & 0x0F;
            std::uint64_t len = b1 & 0x7F;
            if (b0 & 0x70) {
                return fail_locked(1002, "The client frame set reserved bits to [" + rt::str(Int((b0 >> 4) & 7)) +
                                             "] which was not supported by this endpoint");
            }
            if ((op > op_binary && op < op_close) || op > op_pong) {
                return fail_locked(1002, "A WebSocket frame was sent with an unrecognised opCode of [" + rt::str(Int(op)) + "]");
            }
            if (!(b1 & 0x80)) return fail_locked(1002, "The client frame was not masked but all client frames must be masked");
            if (control && !fin) return fail_locked(1002, "A control frame was fragmented");
            if (control && len > 125) return fail_locked(1002, "A control frame had a payload of more than 125 bytes");
            if (!control && op == op_continuation && !fragment_) {
                return fail_locked(1002, "A continuation frame was received when a new message was expected");
            }
            if (!control && op != op_continuation && fragment_) {
                return fail_locked(1002, "A new message was started when a continuation frame was expected");
            }
            std::size_t head = 2;
            if (len == 126) {
                if (have < 4) break;
                len = static_cast<std::uint64_t>(static_cast<unsigned char>(in_[at + 2])) << 8 |
                      static_cast<unsigned char>(in_[at + 3]);
                if (len < 126) return fail_locked(1002, "A frame length was not minimally encoded");
                head = 4;
            } else if (len == 127) {
                if (have < 10) break;
                len = 0;
                for (int i = 2; i < 10; i++) len = len << 8 | static_cast<unsigned char>(in_[at + i]);
                if (len >> 63) return fail_locked(1002, "A frame length had its most significant bit set");
                if (len < 65536) return fail_locked(1002, "A frame length was not minimally encoded");
                head = 10;
            }
            if (!control) {
                std::uint8_t kind = op ? op : fragment_;
                if (!discard_ && kind == op_binary) { // no byte arrays: the handler closes the session
                    discard_ = true;
                    push_locked({Event::Binary, String(), 0});
                }
                if (discard_) { // closing: data is dropped as it comes
                    at += head;
                    skip_ = len + 4;
                    fragment_ = fin ? 0 : kind;
                    continue;
                }
                auto limit = static_cast<std::uint64_t>(text_limit.load());
                if (len > limit || message_.size() + len > limit) {
                    return fail_locked(1009, "The decoded text message was too big for the output buffer and the "
                                             "endpoint does not support partial messages");
                }
            }
            if (have < head + 4 + len) break;
            char *mask = &in_[at + head], *payload = mask + 4;
            auto n = static_cast<std::size_t>(len);
            for (std::size_t i = 0; i < n; i++) payload[i] = static_cast<char>(payload[i] ^ mask[i & 3]);
            at += head + 4 + n;
            if (op == op_ping) {
                send_pong_locked(String(payload, n));
            } else if (op == op_pong) {
                if (!discard_) message_locked({Event::Pong, String(payload, n), 0});
            } else if (op == op_close) {
                Int code = 1005;
                String reason;
                if (n == 1) return fail_locked(1002, "The client sent a close frame with a single byte payload which is not valid");
                if (n >= 2) {
                    code = static_cast<unsigned char>(payload[0]) << 8 | static_cast<unsigned char>(payload[1]);
                    bool valid = (code >= 1000 && code <= 1014 && code != 1004 && code != 1005 && code != 1006) ||
                                 (code >= 3000 && code <= 4999);
                    if (!valid) return fail_locked(1002, "The client sent an invalid close code [" + rt::str(code) + "]");
                    reason.assign(payload + 2, n - 2);
                    Utf8 check;
                    if (!check.feed(reason.data(), reason.size()) || !check.complete()) {
                        return fail_locked(1007, "A WebSocket close frame was received with a close reason that "
                                                 "contained invalid UTF-8 byte sequences");
                    }
                }
                peer_closed_ = true;
                if (!terminal_ && !closed_) {
                    terminal_ = true;
                    push_locked({Event::PeerClose, reason, code});
                }
            } else {
                if (op) {
                    fragment_ = op;
                    utf8_ = Utf8();
                }
                if (!utf8_.feed(payload, n) || (fin && !utf8_.complete())) {
                    return fail_locked(1007, "A WebSocket text frame was received that could not be decoded to UTF-8 "
                                             "because it contained invalid byte sequences");
                }
                message_.append(payload, n);
                if (fin) {
                    fragment_ = 0;
                    message_locked({Event::Text, std::move(message_), 0});
                    message_ = String();
                }
            }
        }
        if (!failed_) in_.erase(0, at);
        if (in_.empty() && in_.capacity() > 4096) String().swap(in_);
    }

    std::size_t message_bytes() const {
        return std::max<std::size_t>(64 * 1024, 2 * static_cast<std::size_t>(text_limit.load()));
    }
    // A message for the handler; too many waiting stop the reading.
    void message_locked(Event e) {
        pending_++;
        pending_bytes_ += e.text.size();
        push_locked(std::move(e));
        if (pending_ >= queued_messages || pending_bytes_ >= message_bytes()) paused_ = true;
    }
    void forget_locked(const Event &e) {
        if (e.kind != Event::Text && e.kind != Event::Pong) return;
        pending_--;
        pending_bytes_ -= e.text.size();
    }

    void push_locked(Event e) {
        events_.push_back(std::move(e));
        if (!running_ && host_) schedule_locked();
    }
    void schedule_locked() {
        running_ = true;
        auto self = std::static_pointer_cast<Socket>(shared_from_this());
        if (!host_->run([self] { self->drain(); })) running_ = false;
    }

    // On a worker.
    void drain() {
        for (int i = 0; i < 32; i++) {
            Event e{Event::Open, String(), 0};
            {
                std::lock_guard<std::mutex> lk(m_);
                if (events_.empty()) {
                    running_ = false;
                    return;
                }
                e = std::move(events_.front());
                events_.pop_front();
                forget_locked(e);
                if (paused_ && pending_ <= queued_messages / 2 && pending_bytes_ <= message_bytes() / 2) {
                    paused_ = false;
                    host_->changed(shared_from_this());
                }
            }
            dispatch(e);
        }
        std::lock_guard<std::mutex> lk(m_); // others get a turn
        if (events_.empty()) running_ = false;
        else schedule_locked();
    }

    // Marks the session closed, after sending a close frame if it is to answer
    // one. False: afterConnectionClosed comes, or came, by another way.
    bool finish(const String *reply) {
        std::lock_guard<std::mutex> lk(m_);
        if (closed_) return false;
        if (reply) send_close_locked(*reply);
        closed_ = true;
        if (host_) host_->changed(shared_from_this());
        return true;
    }
    bool closed() {
        std::lock_guard<std::mutex> lk(m_);
        return closed_;
    }

    void dispatch(Event &e); // below, with the classes

    std::mutex m_;
    std::condition_variable cv_; // a frame was sent, or none will be
    std::shared_ptr<web::detail::UpgradeHost> host_;
    // Output.
    std::deque<Frame> out_;
    std::size_t front_sent_ = 0;
    std::uint64_t seq_ = 0, sent_ = 0;
    Clock::time_point front_since_{}, close_deadline_ = Clock::time_point::max();
    // Input.
    String in_, message_;
    std::uint64_t skip_ = 0;
    std::uint8_t fragment_ = 0; // the opcode of the message being collected
    Utf8 utf8_;
    // Callbacks.
    std::deque<Event> events_;
    std::size_t pending_ = 0, pending_bytes_ = 0;
    bool running_ = false, paused_ = false;

    bool closed_ = false;       // afterConnectionClosed is queued or called
    bool closed_here_ = false;  // by close()
    bool close_queued_ = false; // our close frame is
    bool peer_closed_ = false;  // theirs has come
    bool terminal_ = false;     // how the input ends is queued
    bool failed_ = false, discard_ = false, eof_ = false, shut_ = false, dead_ = false;
};

} // namespace detail

// ---- Messages and statuses ------------------------------------------------------

// Spring's CloseStatus.
class CloseStatus : public Object {
public:
    static constexpr const char *coil_qualified = "coil.web.socket.CloseStatus";
    static constexpr const char *coil_simple = "CloseStatus";
    static const Nullable<CloseStatus> NORMAL, GOING_AWAY, PROTOCOL_ERROR, NOT_ACCEPTABLE, NO_STATUS_CODE,
        NO_CLOSE_FRAME, BAD_DATA, POLICY_VIOLATION, TOO_BIG_TO_PROCESS, REQUIRED_EXTENSION, SERVER_ERROR,
        SERVICE_RESTARTED, SERVICE_OVERLOAD, TLS_HANDSHAKE_FAILURE, SESSION_NOT_RELIABLE;

    CloseStatus() = default;
    explicit CloseStatus(const Nullable<Int> &code) : code_(check(code)) {}
    CloseStatus(const Nullable<Int> &code, const Nullable<String> &reason) : code_(check(code)), reason_(reason) {}

    Nullable<Int> getCode() const { return code_; }
    Nullable<String> getReason() const { return reason_; }
    Nullable<CloseStatus> withReason(const Nullable<String> &reason) const { return CloseStatus(Int(code_), reason); }
    Nullable<Boolean> equalsCode(const Nullable<CloseStatus> &o) const { return !o.is_null() && o.unchecked().code_ == code_; }

    Int code() const { return code_; }
    String reason() const { return reason_.is_null() ? String() : reason_.unchecked(); }

    String coil_str() const {
        return "CloseStatus[code=" + rt::str(code_) + ", reason=" + (reason_.is_null() ? String("null") : reason_.unchecked()) + "]";
    }
    bool coil_eq(const CloseStatus &o) const { return code_ == o.code_ && reason_.is_null() == o.reason_.is_null() && reason() == o.reason(); }
    Int coil_hash() const { return code_ * 29 + rt::jhash(reason()); }
    Nullable<String> toString() const { return coil_str(); }
    Nullable<Int> hashCode() const { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<CloseStatus> &o) const { return !o.is_null() && coil_eq(o.unchecked()); }

private:
    static Int check(const Nullable<Int> &code) {
        Int c = rt::need(code, "status code is null");
        if (c < 1000 || c >= 5000) throw Panic("IllegalArgumentException: Invalid status code");
        return c;
    }
    Int code_ = 1000;
    Nullable<String> reason_;
};

inline const Nullable<CloseStatus> CloseStatus::NORMAL = CloseStatus(Int(1000));
inline const Nullable<CloseStatus> CloseStatus::GOING_AWAY = CloseStatus(Int(1001));
inline const Nullable<CloseStatus> CloseStatus::PROTOCOL_ERROR = CloseStatus(Int(1002));
inline const Nullable<CloseStatus> CloseStatus::NOT_ACCEPTABLE = CloseStatus(Int(1003));
inline const Nullable<CloseStatus> CloseStatus::NO_STATUS_CODE = CloseStatus(Int(1005));
inline const Nullable<CloseStatus> CloseStatus::NO_CLOSE_FRAME = CloseStatus(Int(1006));
inline const Nullable<CloseStatus> CloseStatus::BAD_DATA = CloseStatus(Int(1007));
inline const Nullable<CloseStatus> CloseStatus::POLICY_VIOLATION = CloseStatus(Int(1008));
inline const Nullable<CloseStatus> CloseStatus::TOO_BIG_TO_PROCESS = CloseStatus(Int(1009));
inline const Nullable<CloseStatus> CloseStatus::REQUIRED_EXTENSION = CloseStatus(Int(1010));
inline const Nullable<CloseStatus> CloseStatus::SERVER_ERROR = CloseStatus(Int(1011));
inline const Nullable<CloseStatus> CloseStatus::SERVICE_RESTARTED = CloseStatus(Int(1012));
inline const Nullable<CloseStatus> CloseStatus::SERVICE_OVERLOAD = CloseStatus(Int(1013));
inline const Nullable<CloseStatus> CloseStatus::TLS_HANDSHAKE_FAILURE = CloseStatus(Int(1015));
inline const Nullable<CloseStatus> CloseStatus::SESSION_NOT_RELIABLE = CloseStatus(Int(4500));

#define COIL_WS_MESSAGE(NAME)                                                                          \
    class NAME : public Object {                                                                       \
    public:                                                                                            \
        static constexpr const char *coil_qualified = "coil.web.socket." #NAME;                        \
        static constexpr const char *coil_simple = #NAME;                                              \
        NAME() = default;                                                                              \
        explicit NAME(const Nullable<String> &payload) : payload_(rt::need(payload, "payload is null")) {} \
        Nullable<String> getPayload() { return payload_; }                                             \
        Nullable<Int> getPayloadLength() { return static_cast<Int>(payload_.size()); }                 \
        const String &payload() const { return payload_; }                                             \
        String coil_str() const {                                                                      \
            return #NAME " payload=[" + payload_ + "], byteCount=" + rt::str(Int(payload_.size())) + ", last=true"; \
        }                                                                                              \
        bool coil_eq(const NAME &o) const { return payload_ == o.payload_; }                           \
        Int coil_hash() const { return rt::jhash(payload_); }                                          \
        Nullable<String> toString() { return coil_str(); }                                             \
        Nullable<Int> hashCode() { return coil_hash(); }                                               \
        Nullable<Boolean> equals(const Nullable<NAME> &o) { return !o.is_null() && coil_eq(o.unchecked()); } \
                                                                                                       \
    private:                                                                                           \
        String payload_;                                                                               \
    };
COIL_WS_MESSAGE(TextMessage)
COIL_WS_MESSAGE(PingMessage)
COIL_WS_MESSAGE(PongMessage)
#undef COIL_WS_MESSAGE

class OverflowStrategy : public Object {
public:
    static constexpr const char *coil_qualified = "coil.web.socket.OverflowStrategy";
    static constexpr const char *coil_simple = "OverflowStrategy";
    static const Nullable<OverflowStrategy> TERMINATE, DROP;

    OverflowStrategy() = default;
    explicit OverflowStrategy(bool drop) : drop_(drop) {}
    bool drop() const { return drop_; }
    Nullable<String> name() const { return coil_str(); }

    String coil_str() const { return drop_ ? "DROP" : "TERMINATE"; }
    bool coil_eq(const OverflowStrategy &o) const { return drop_ == o.drop_; }
    Int coil_hash() const { return drop_ ? 1 : 0; }
    Nullable<String> toString() const { return coil_str(); }
    Nullable<Int> hashCode() const { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<OverflowStrategy> &o) const { return !o.is_null() && coil_eq(o.unchecked()); }

private:
    bool drop_ = false;
};
inline const Nullable<OverflowStrategy> OverflowStrategy::TERMINATE = OverflowStrategy(false);
inline const Nullable<OverflowStrategy> OverflowStrategy::DROP = OverflowStrategy(true);

// ---- Sessions -------------------------------------------------------------------

// The attributes of a session: a handle that interceptors and handlers share,
// where Spring has a ConcurrentHashMap.
class WebSocketAttributes : public Object {
public:
    static constexpr bool coil_handle = true;
    static constexpr const char *coil_qualified = "coil.web.socket.WebSocketAttributes";
    static constexpr const char *coil_simple = "WebSocketAttributes";
    WebSocketAttributes() = default;
    explicit WebSocketAttributes(std::shared_ptr<detail::Attributes> a) : a_(std::move(a)) {}

    Nullable<Any> get(const Nullable<String> &name) {
        const String &n = key(name);
        std::lock_guard<std::mutex> lk(a_->m);
        for (const auto &i : a_->items) {
            if (i.first == n) return Nullable<Any>(i.second);
        }
        return null;
    }
    Nullable<Any> getOrDefault(const Nullable<String> &name, const Nullable<Any> &other) {
        Nullable<Any> v = get(name);
        return v.is_null() ? other : v;
    }
    // Returns what was there; a null value removes.
    Nullable<Any> put(const Nullable<String> &name, const Nullable<Any> &value) {
        if (value.is_null()) return remove(name);
        const String &n = key(name);
        std::lock_guard<std::mutex> lk(a_->m);
        for (auto &i : a_->items) {
            if (i.first != n) continue;
            Nullable<Any> old(i.second);
            i.second = value.unchecked();
            return old;
        }
        a_->items.emplace_back(n, value.unchecked());
        return null;
    }
    Nullable<Any> remove(const Nullable<String> &name) {
        const String &n = key(name);
        std::lock_guard<std::mutex> lk(a_->m);
        for (auto i = a_->items.begin(); i != a_->items.end(); ++i) {
            if (i->first != n) continue;
            Nullable<Any> old(i->second);
            a_->items.erase(i);
            return old;
        }
        return null;
    }
    Nullable<Boolean> containsKey(const Nullable<String> &name) { return !get(name).is_null(); }
    Nullable<Int> size() {
        std::lock_guard<std::mutex> lk(a_->m);
        return static_cast<Int>(a_->items.size());
    }
    Nullable<Boolean> isEmpty() { return size().unchecked() == 0; }
    Nullable<util::Set<String>> keySet() {
        util::Set<String> out;
        std::lock_guard<std::mutex> lk(a_->m);
        for (const auto &i : a_->items) out.add(Nullable<String>(i.first));
        return out;
    }

    String coil_str() const { return "WebSocketAttributes"; }
    bool coil_eq(const WebSocketAttributes &o) const { return a_ == o.a_; }
    Int coil_hash() const { return static_cast<Int>(reinterpret_cast<std::uintptr_t>(a_.get()) >> 4); }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<WebSocketAttributes> &o) { return !o.is_null() && coil_eq(o.unchecked()); }

private:
    static const String &key(const Nullable<String> &name) {
        if (name.is_null()) throw Panic("NullPointerException: attribute name is null");
        return name.unchecked();
    }
    std::shared_ptr<detail::Attributes> a_;
};

// A handle: copies are the same session. A ConcurrentWebSocketSessionDecorator
// also has limits of its own, which copies keep.
class WebSocketSession : public Object {
public:
    static constexpr bool coil_handle = true;
    static constexpr const char *coil_qualified = "coil.web.socket.WebSocketSession";
    static constexpr const char *coil_simple = "WebSocketSession";
    WebSocketSession() = default;
    explicit WebSocketSession(std::shared_ptr<detail::Socket> s) : s_(std::move(s)) {}

    Nullable<String> getId() { return s_->id; }
    Nullable<String> getUri() { return s_->uri; }
    Nullable<WebSocketAttributes> getAttributes() { return WebSocketAttributes(s_->attributes); }
    Nullable<security::Principal> getPrincipal() { return s_->principal; }
    Nullable<String> getRemoteAddress() { return s_->remote; }
    Nullable<String> getAcceptedProtocol() {
        return s_->protocol.empty() ? Nullable<String>() : Nullable<String>(s_->protocol);
    }
    Nullable<util::Map<String, String>> getHandshakeHeaders() {
        util::Map<String, String> m;
        for (const auto &h : s_->headers) {
            Nullable<String> before = m.get(h.first);
            m.put(h.first, before.is_null() ? h.second : before.unchecked() + ", " + h.second);
        }
        return m;
    }
    Nullable<String> getHandshakeHeader(const Nullable<String> &name) {
        const String &n = rt::need(name, "getHandshakeHeader() name is null");
        for (const auto &h : s_->headers) {
            if (http::detail::iequals(h.first, n)) return h.second;
        }
        return null;
    }
    Nullable<Boolean> isOpen() { return s_->open(); }

    void sendMessage(const Nullable<TextMessage> &m) { send(detail::op_text, message(m).payload()); }
    void sendMessage(const Nullable<PingMessage> &m) { send(detail::op_ping, message(m).payload()); }
    void sendMessage(const Nullable<PongMessage> &m) { send(detail::op_pong, message(m).payload()); }
    void close() { s_->close(1000, String()); }
    void close(const Nullable<CloseStatus> &status) {
        const CloseStatus &c = status.is_null() ? CloseStatus::NORMAL.unchecked() : status.unchecked();
        s_->close(c.code(), c.reason());
    }
    void setTextMessageSizeLimit(const Nullable<Int> &limit) {
        s_->text_limit = std::max<Int>(0, rt::need(limit, "setTextMessageSizeLimit() limit is null"));
    }
    Nullable<Int> getTextMessageSizeLimit() { return s_->text_limit.load(); }

    String coil_str() const { return "StandardWebSocketSession[id=" + s_->id + ", uri=" + s_->uri + "]"; }
    bool coil_eq(const WebSocketSession &o) const { return s_ == o.s_; }
    Int coil_hash() const { return rt::jhash(s_->id); }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<WebSocketSession> &o) { return !o.is_null() && coil_eq(o.unchecked()); }

protected:
    std::shared_ptr<detail::Socket> s_;
    std::shared_ptr<detail::Decorator> limits_;

private:
    template <class M>
    static const M &message(const Nullable<M> &m) {
        if (m.is_null()) throw Panic("IllegalArgumentException: message must not be null");
        return m.unchecked();
    }
    void send(std::uint8_t opcode, const String &payload) { s_->send(opcode, payload, limits_.get()); }
};

// Spring's ConcurrentWebSocketSessionDecorator: a send never waits for the
// client; what it hasn't taken is buffered, up to the limits.
class ConcurrentWebSocketSessionDecorator : public WebSocketSession {
public:
    static constexpr const char *coil_qualified = "coil.web.socket.ConcurrentWebSocketSessionDecorator";
    static constexpr const char *coil_simple = "ConcurrentWebSocketSessionDecorator";
    ConcurrentWebSocketSessionDecorator() = default;
    ConcurrentWebSocketSessionDecorator(const Nullable<WebSocketSession> &session, const Nullable<Int> &time_limit,
                                        const Nullable<Int> &buffer_limit,
                                        const Nullable<OverflowStrategy> &strategy = OverflowStrategy::TERMINATE)
        : WebSocketSession(rt::need(session, "delegate session is null")) {
        limits_ = std::make_shared<detail::Decorator>(detail::Decorator{
            rt::need(time_limit, "sendTimeLimit is null"),
            static_cast<std::size_t>(std::max<Int>(0, rt::need(buffer_limit, "bufferSizeLimit is null"))),
            rt::need(strategy, "overflowStrategy is null").drop()});
    }
    Nullable<Int> getSendTimeLimit() { return limits_->time_limit; }
    Nullable<Int> getBufferSizeLimit() { return static_cast<Int>(limits_->buffer_limit); }
    Nullable<Int> getBufferSize() { return static_cast<Int>(s_->buffer_size()); }
    Nullable<Int> getTimeSinceSendStarted() { return s_->since_send_started(); }
    Nullable<Boolean> equals(const Nullable<ConcurrentWebSocketSessionDecorator> &o) {
        return !o.is_null() && coil_eq(o.unchecked());
    }
    using WebSocketSession::equals;
};

// ---- Handlers -------------------------------------------------------------------

// Spring's WebSocketHandler.
class WebSocketHandler : public virtual Poly {
public:
    virtual void afterConnectionEstablished(Nullable<WebSocketSession> session) = 0;
    virtual void handleMessage(Nullable<WebSocketSession> session, Nullable<TextMessage> message) = 0;
    virtual void handleTransportError(Nullable<WebSocketSession> session,
                                      Nullable<::coil_user::coil::lang::Exception> exception) = 0;
    virtual void afterConnectionClosed(Nullable<WebSocketSession> session, Nullable<CloseStatus> status) = 0;
    virtual void coil_pong(Nullable<WebSocketSession>, Nullable<PongMessage>) {}
    WebSocketHandler *coil_clone() const override = 0;
};

// Spring's TextWebSocketHandler.
class TextWebSocketHandler : public virtual WebSocketHandler {
public:
    void afterConnectionEstablished(Nullable<WebSocketSession>) override {}
    void handleMessage(Nullable<WebSocketSession> session, Nullable<TextMessage> message) override {
        handleTextMessage(std::move(session), std::move(message));
    }
    void handleTransportError(Nullable<WebSocketSession>, Nullable<::coil_user::coil::lang::Exception>) override {}
    void afterConnectionClosed(Nullable<WebSocketSession>, Nullable<CloseStatus>) override {}
    void coil_pong(Nullable<WebSocketSession> session, Nullable<PongMessage> message) override {
        handlePongMessage(std::move(session), std::move(message));
    }
    TextWebSocketHandler *coil_clone() const override = 0;

protected:
    virtual void handleTextMessage(Nullable<WebSocketSession>, Nullable<TextMessage>) {}
    virtual void handlePongMessage(Nullable<WebSocketSession>, Nullable<PongMessage>) {}
};

class SubProtocolCapable : public virtual Poly {
public:
    virtual Nullable<util::List<String>> getSubProtocols() = 0;
    SubProtocolCapable *coil_clone() const override = 0;
};

class HandshakeInterceptor : public virtual Poly {
public:
    virtual Nullable<Boolean> beforeHandshake(Nullable<http::Request> request, Nullable<http::Response> response,
                                              Nullable<WebSocketHandler> handler,
                                              Nullable<WebSocketAttributes> attributes) = 0;
    virtual void afterHandshake(Nullable<http::Request> request, Nullable<http::Response> response,
                                Nullable<WebSocketHandler> handler,
                                Nullable<::coil_user::coil::lang::Exception> exception) = 0;
    HandshakeInterceptor *coil_clone() const override = 0;
};

inline void detail::Socket::dispatch(Event &e) {
    auto self = std::static_pointer_cast<Socket>(shared_from_this());
    Nullable<WebSocketSession> session{WebSocketSession(self)};
    if (handler.ref().is_null()) return;
    WebSocketHandler &h = handler.ref().get("handler");
    // Spring's ExceptionWebSocketHandlerDecorator.
    auto guarded = [&](auto call) {
        try {
            call();
        } catch (const std::exception &ex) {
            const auto *panic = dynamic_cast<const Panic *>(&ex);
            socket_log().error("Closing session due to exception for {}: {}", session.unchecked().coil_str(),
                               panic ? panic->trace() : String(ex.what()));
            close(1011, String());
        }
    };
    auto after_closed = [&](Int code, const String &reason) { // the last callback
        try {
            h.afterConnectionClosed(session, CloseStatus(code, reason.empty() ? Nullable<String>() : Nullable<String>(reason)));
        } catch (const std::exception &ex) {
            socket_log().warn("Unhandled exception after connection closed for {}: {}", session.unchecked().coil_str(),
                              String(ex.what()));
        }
        handler = Shared<WebSocketHandler>(); // a handler that keeps its sessions is no circle
    };
    auto transport_error = [&](const String &why) {
        if (errors().transport && !closed()) guarded([&] { errors().transport(h, session, why); });
    };
    switch (e.kind) {
    case Event::Open: guarded([&] { h.afterConnectionEstablished(session); }); break;
    case Event::Text: guarded([&] { h.handleMessage(session, TextMessage(Nullable<String>(std::move(e.text)))); }); break;
    case Event::Pong: guarded([&] { h.coil_pong(session, PongMessage(Nullable<String>(std::move(e.text)))); }); break;
    case Event::Binary: close(1003, "Binary messages not supported"); break;
    case Event::PeerClose: {
        String reply = close_payload(e.code, String());
        if (finish(&reply)) after_closed(e.code, e.text);
        break;
    }
    case Event::Fail: {
        transport_error(e.text);
        String reply = close_payload(e.code, e.text);
        if (finish(&reply)) after_closed(e.code, e.text);
        break;
    }
    case Event::Lost:
        transport_error(e.text);
        if (finish(nullptr)) after_closed(1006, String());
        break;
    case Event::Closed: after_closed(e.code, e.text); break;
    }
}

// ---- Configuration --------------------------------------------------------------

namespace detail {

// What a registration says: handlers by path, and what their handshakes pass.
struct Registration {
    std::vector<std::pair<Shared<WebSocketHandler>, std::vector<String>>> handlers;
    std::vector<Shared<HandshakeInterceptor>> interceptors;
    cors::Rules origins;
};

} // namespace detail

class WebSocketHandlerRegistration : public Object {
public:
    static constexpr bool coil_handle = true;
    static constexpr const char *coil_qualified = "coil.web.socket.WebSocketHandlerRegistration";
    static constexpr const char *coil_simple = "WebSocketHandlerRegistration";
    using Ref = Nullable<WebSocketHandlerRegistration>;
    using Interceptor = Shared<HandshakeInterceptor>;
    using Strings = Nullable<util::List<String>>;
    WebSocketHandlerRegistration() = default;
    explicit WebSocketHandlerRegistration(std::shared_ptr<detail::Registration> r) : r_(std::move(r)) {}

    Ref addHandler(const Shared<WebSocketHandler> &handler, const Nullable<String> &path, const Strings &more) {
        if (handler.ref().is_null()) throw Panic("IllegalArgumentException: Handler must not be null");
        std::vector<String> paths{rt::need(path, "path is null")};
        for (const auto &p : rt::need(more, "paths are null").coil_items()) paths.push_back(rt::need(p, "path is null"));
        for (String &p : paths) {
            if (p.empty() || p[0] != '/') p = "/" + p;
        }
        r_->handlers.emplace_back(handler, std::move(paths));
        return *this;
    }
    Ref addInterceptors(const Interceptor &a) { return add({a}); }
    Ref addInterceptors(const Interceptor &a, const Interceptor &b) { return add({a, b}); }
    Ref addInterceptors(const Interceptor &a, const Interceptor &b, const Interceptor &c) { return add({a, b, c}); }
    Ref addInterceptors(const Interceptor &a, const Interceptor &b, const Interceptor &c, const Interceptor &d) {
        return add({a, b, c, d});
    }
    Ref setAllowedOrigins(const Nullable<String> &first, const Strings &more) {
        r_->origins.origins = list(first, more);
        return *this;
    }
    Ref setAllowedOriginPatterns(const Nullable<String> &first, const Strings &more) {
        r_->origins.patterns = list(first, more);
        return *this;
    }

    String coil_str() const { return "WebSocketHandlerRegistration"; }
    bool coil_eq(const WebSocketHandlerRegistration &o) const { return r_ == o.r_; }
    Int coil_hash() const { return static_cast<Int>(reinterpret_cast<std::uintptr_t>(r_.get()) >> 4); }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Ref &o) { return !o.is_null() && coil_eq(o.unchecked()); }

private:
    Ref add(std::initializer_list<Interceptor> all) {
        for (const Interceptor &i : all) {
            if (i.ref().is_null()) throw Panic("IllegalArgumentException: Interceptor must not be null");
            r_->interceptors.push_back(i);
        }
        return *this;
    }
    static std::vector<String> list(const Nullable<String> &first, const Strings &more) {
        std::vector<String> out{cors::trim_slash(rt::need(first, "origin is null"))};
        for (const auto &o : rt::need(more, "origins are null").coil_items()) {
            out.push_back(cors::trim_slash(rt::need(o, "origin is null")));
        }
        return out;
    }
    std::shared_ptr<detail::Registration> r_;
};

class WebSocketHandlerRegistry : public Object {
public:
    static constexpr bool coil_handle = true;
    static constexpr const char *coil_qualified = "coil.web.socket.WebSocketHandlerRegistry";
    static constexpr const char *coil_simple = "WebSocketHandlerRegistry";
    using All = std::vector<std::shared_ptr<detail::Registration>>;

    Nullable<WebSocketHandlerRegistration> addHandler(const Shared<WebSocketHandler> &handler, const Nullable<String> &path,
                                                      const Nullable<util::List<String>> &more) {
        auto r = std::make_shared<detail::Registration>();
        all_->push_back(r);
        return WebSocketHandlerRegistration(r).addHandler(handler, path, more);
    }
    const All &registrations() const { return *all_; }

    String coil_str() const { return "WebSocketHandlerRegistry"; }
    bool coil_eq(const WebSocketHandlerRegistry &o) const { return all_ == o.all_; }
    Int coil_hash() const { return static_cast<Int>(reinterpret_cast<std::uintptr_t>(all_.get()) >> 4); }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<WebSocketHandlerRegistry> &o) { return !o.is_null() && coil_eq(o.unchecked()); }

private:
    std::shared_ptr<All> all_ = std::make_shared<All>();
};

class WebSocketConfigurer : public virtual Poly {
public:
    virtual void registerWebSocketHandlers(Nullable<WebSocketHandlerRegistry> registry) = 0;
    WebSocketConfigurer *coil_clone() const override = 0;
};

// ---- The handshake --------------------------------------------------------------

namespace detail {

// An interceptor's afterHandshake(): `failed` is the exception that ended the
// handshake, caught, or nullptr.
using After = void (*)(HandshakeInterceptor &, const Nullable<http::Request> &, const Nullable<http::Response> &,
                       WebSocketHandler &, bool failed);
inline After &after_handshake() {
    static After f = nullptr;
    return f;
}

inline bool has_token(const String *header, const char *token) {
    if (!header) return false;
    for (const String &t : cors::split_commas(*header)) {
        if (http::detail::iequals(t, token)) return true;
    }
    return false;
}

inline bool valid_key(const String &key) { // 16 bytes in base64
    if (key.size() != 24 || key.compare(22, 2, "==") != 0) return false;
    for (std::size_t i = 0; i < 22; i++) {
        auto c = static_cast<unsigned char>(key[i]);
        if (!std::isalnum(c) && c != '+' && c != '/') return false;
    }
    return key[21] == 'A' || key[21] == 'Q' || key[21] == 'g' || key[21] == 'w';
}

// Spring's AbstractHandshakeHandler: sets up the 101 answer, or the refusal.
inline bool upgrade(const http::detail::RequestData &req, web::Response &resp, WebSocketHandler &h) {
    static const Logger log("coil.web.socket.server.support.DefaultHandshakeHandler");
    auto refuse = [&](Int status, const char *why) {
        if (why) log.error("Handshake failed due to {}", String(why));
        resp.status = status;
        return false;
    };
    if (req.method != "GET") {
        resp.headers.emplace_back("Allow", "GET");
        return refuse(405, nullptr);
    }
    const String *up = req.header("Upgrade");
    if (!up || !http::detail::iequals(boot::detail::trim(*up), "websocket")) {
        return refuse(400, "invalid Upgrade header: Can \"Upgrade\" only to \"WebSocket\".");
    }
    if (!has_token(req.header("Connection"), "upgrade")) return refuse(400, "invalid Connection header: \"Connection\" must be upgrade.");
    if (req.version != "HTTP/1.1") return refuse(400, "a request that is not HTTP/1.1");
    const String *version = req.header("Sec-WebSocket-Version");
    if (!version || boot::detail::trim(*version) != "13") {
        resp.headers.emplace_back("Sec-WebSocket-Version", "13");
        return refuse(426, "an unsupported WebSocket version");
    }
    const String *key = req.header("Sec-WebSocket-Key");
    if (!key || !valid_key(*key)) return refuse(400, "a missing or invalid \"Sec-WebSocket-Key\" header");
    const String *length = req.header("Content-Length");
    if ((length && boot::detail::trim(*length) != "0") || req.header("Transfer-Encoding")) {
        return refuse(400, "a handshake request with a body");
    }
    resp.status = 101;
    resp.headers.emplace_back("Upgrade", "websocket");
    resp.headers.emplace_back("Connection", "upgrade");
    resp.headers.emplace_back("Sec-WebSocket-Accept",
                              String(security::crypto::base64(security::crypto::sha1(*key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"))));
    const String *offered = req.header("Sec-WebSocket-Protocol");
    if (auto *capable = offered ? dynamic_cast<SubProtocolCapable *>(&h) : nullptr) {
        Nullable<util::List<String>> supported = capable->getSubProtocols();
        for (const String &wanted : cors::split_commas(*offered)) {
            bool ok = false;
            if (!supported.is_null()) {
                for (const auto &s : supported.unchecked().coil_items()) {
                    ok = ok || (!s.is_null() && http::detail::iequals(s.unchecked(), wanted));
                }
            }
            if (!ok) continue;
            resp.headers.emplace_back("Sec-WebSocket-Protocol", wanted);
            break;
        }
    }
    return true;
}

// Spring's WebSocketHttpRequestHandler: the interceptors, the origin check and
// the handshake, after the filters.
inline void handshake(Exchange &x, const Registration &r, const Shared<WebSocketHandler> &handler, Int text_limit) {
    const std::shared_ptr<http::detail::RequestData> &req = x.data();
    WebSocketHandler &h = handler.ref().get("handler");
    auto attributes = std::make_shared<Attributes>();
    Nullable<http::Request> request = http::Request(req);
    Nullable<http::Response> response = x.response_handle();
    std::size_t passed = 0;
    auto after = [&](bool failed) {
        for (std::size_t i = passed; i-- > 0;) {
            try {
                after_handshake()(r.interceptors[i].ref().get("interceptor"), request, response, h, failed);
            } catch (const std::exception &e) {
                static const Logger log("coil.web.socket.server.support.HandshakeInterceptorChain");
                log.warn("Exception from afterHandshake: {}", String(e.what()));
            }
        }
    };
    bool upgraded = false;
    try {
        for (const Shared<HandshakeInterceptor> &i : r.interceptors) {
            Nullable<Boolean> ok = i.ref().get("interceptor").beforeHandshake(
                request, response, Nullable<WebSocketHandler>::borrow(&h), WebSocketAttributes(attributes));
            if (ok.is_null() || !ok.unchecked()) return after(false);
            passed++;
        }
        const String *origin = req->header("Origin");
        if (origin && cors::is_cors_request(*req) && !cors::check_origin(r.origins, *origin)) {
            x.response.status = 403;
            return after(false);
        }
        upgraded = upgrade(*req, x.response, h);
        if (upgraded) {
            auto s = std::make_shared<Socket>();
            s->id = security::detail::random_uuid();
            s->uri = req->has_query ? req->path + "?" + req->query : req->path;
            s->remote = req->remote;
            s->headers = req->headers;
            for (const auto &header : x.response.headers) {
                if (header.first == "Sec-WebSocket-Protocol") s->protocol = header.second;
            }
            s->principal = security::detail::authentication_param<security::Principal>();
            s->attributes = attributes;
            s->handler = handler;
            s->text_limit = text_limit;
            x.response.upgrade = s;
        }
    } catch (...) {
        after(true);
        throw;
    }
    after(false);
}

template <class E>
void transport_error(WebSocketHandler &h, const Nullable<WebSocketSession> &session, const String &why) {
    Any thrown = rt::make_throwable()("IOException", Nullable<String>(why));
    h.handleTransportError(session, Nullable<E>(*thrown.view().template as<E>()));
}

template <class E>
void after_handshake_call(HandshakeInterceptor &i, const Nullable<http::Request> &request,
                          const Nullable<http::Response> &response, WebSocketHandler &h, bool failed) {
    Nullable<E> exception;
    if (failed) {
        rt::Caught caught;
        if (caught.is<E>()) exception = caught.get<E>();
    }
    i.afterHandshake(request, response, Nullable<WebSocketHandler>::borrow(&h), exception);
}

// Called by the generated coil_boot_context() of an application that has
// WebSocketConfigurer beans; E is coil.lang.Exception.
template <class E>
void install(boot::Context &ctx) {
    errors().transport = &transport_error<E>;
    after_handshake() = &after_handshake_call<E>;
    ctx.serves();
    boot::detail::State *s = &ctx.state();
    ctx.after_refresh([s] {
        WebSocketHandlerRegistry registry;
        for (auto *c : security::detail::beans_of<WebSocketConfigurer>(*s)) {
            c->get("webSocketConfigurer").registerWebSocketHandlers(registry);
        }
        if (registry.registrations().empty()) return;
        // Tomcat's context parameter, which Spring Boot passes on.
        const String key = "server.servlet.context-parameters.org.apache.tomcat.websocket.textBufferSize";
        Nullable<Int> limit;
        boot::detail::convert(s->property_or(key, "8192"), limit);
        if (limit.is_null() || limit.unchecked() < 1) {
            throw boot::detail::fail("IllegalArgumentException", "Invalid value for '" + key + "'");
        }
        for (const auto &r : registry.registrations()) {
            for (const auto &entry : r->handlers) {
                for (const String &path : entry.second) {
                    Shared<WebSocketHandler> handler = entry.first;
                    Int text_limit = limit.unchecked();
                    web::Route route = make_route(nullptr, path, nullptr, "coil.web.socket.WebSocketHandler",
                                                  [r, handler, text_limit](Exchange &x) {
                                                      handshake(x, *r, handler, text_limit);
                                                  });
                    route.websocket = true;
                    s->routes.push_back(std::move(route));
                }
            }
        }
    });
}

} // namespace detail
} // namespace socket
} // namespace web
} // namespace coil
