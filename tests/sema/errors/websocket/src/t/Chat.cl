module t;

import coil.boot.Component;
import coil.web.socket.CloseStatus;
import coil.web.socket.TextMessage;
import coil.web.socket.TextWebSocketHandler;
import coil.web.socket.WebSocketConfigurer;
import coil.web.socket.WebSocketHandler;
import coil.web.socket.WebSocketHandlerRegistry;
import coil.web.socket.WebSocketSession;

@Component
public class Chat extends TextWebSocketHandler implements WebSocketConfigurer {
    public void registerWebSocketHandlers(WebSocketHandlerRegistry registry) {
        registry.addHandler(this);
        registry.addHandler("chat", "/chat");
        registry.addHandler(this, "/a").addInterceptors(this);
        registry.addHandler(this, "/b").setAllowedOrigins();
        registry.setAllowedOrigins("*");
    }

    void say(WebSocketSession session) {
        session.sendMessage(new TextMessage("unhandled"));
        session.close(CloseStatus.FINE);
        session.sendMessage("text");
    }
}

class Missing implements WebSocketHandler {
}

class Session extends WebSocketSession {
}
