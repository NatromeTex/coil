module t;

import coil.lang.Exception;
import coil.web.socket.PongMessage;
import coil.web.socket.TextWebSocketHandler;
import coil.web.socket.TextMessage;
import coil.web.socket.WebSocketSession;

public class Quiet extends TextWebSocketHandler {
    @Override
    public void handleMessage(WebSocketSession session, TextMessage message) throws Exception {
        super.handleMessage(session, message);
    }

    @Override
    protected void handlePongMessage(WebSocketSession session, PongMessage message) throws Exception {
        super.handlePongMessage(session, message);
    }
}
