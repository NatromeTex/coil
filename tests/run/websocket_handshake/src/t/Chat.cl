module t;

import coil.boot.Autowired;
import coil.boot.Component;
import coil.http.Request;
import coil.http.Response;
import coil.lang.Exception;
import coil.lang.IOException;
import coil.util.List;
import coil.util.Map;
import coil.web.socket.CloseStatus;
import coil.web.socket.HandshakeInterceptor;
import coil.web.socket.PongMessage;
import coil.web.socket.TextMessage;
import coil.web.socket.TextWebSocketHandler;
import coil.web.socket.WebSocketAttributes;
import coil.web.socket.WebSocketConfigurer;
import coil.web.socket.WebSocketHandler;
import coil.web.socket.WebSocketHandlerRegistry;
import coil.web.socket.WebSocketSession;

// A component that is configurer, handler and interceptor at once, and passes
// itself to the registry.
@Component
public class Chat extends TextWebSocketHandler implements WebSocketConfigurer, HandshakeInterceptor {
    private Map<String, WebSocketSession> sessions = new Map<>();
    private Int handshakes = 0;

    public void registerWebSocketHandlers(WebSocketHandlerRegistry registry) {
        registry.addHandler(this, "/chat", "rooms/*").addInterceptors(this);
        registry.addHandler(this, "/open").setAllowedOrigins("*");
        registry.addHandler(new Quiet(), "/shop").setAllowedOrigins("https://shop.example", "https://other.example")
            .addHandler(new TextWebSocketHandler() {
                @Override
                protected void handleTextMessage(WebSocketSession session, TextMessage message) throws Exception {
                    session.sendMessage(message);
                }
            }, "/anonymous");
        registry.addHandler(new Quiet(), "/wild").setAllowedOriginPatterns("https://*.example.org");
    }

    @Override
    protected void handleTextMessage(WebSocketSession session, TextMessage message) throws Exception {
        for (WebSocketSession s : sessions.values()) {
            if (s.isOpen()) s.sendMessage(message);
        }
    }

    @Override
    public void afterConnectionEstablished(WebSocketSession session) {
        sessions.put(session.getId(), session);
    }

    @Override
    public void afterConnectionClosed(WebSocketSession session, CloseStatus status) {
        sessions.remove(session.getId());
    }

    public Boolean beforeHandshake(Request request, Response response, WebSocketHandler handler,
                                   WebSocketAttributes attributes) {
        handshakes++;
        if (request.getParameter("token") == null) return true;
        response.setStatus(403);
        response.setHeader("X-Handshake", "" + handshakes);
        return false;
    }

    public void afterHandshake(Request request, Response response, WebSocketHandler handler, Exception exception) {
    }
}
