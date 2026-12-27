module t;

import coil.boot.Autowired;
import coil.boot.Component;
import coil.web.socket.CloseStatus;
import coil.web.socket.TextMessage;
import coil.web.socket.TextWebSocketHandler;
import coil.web.socket.WebSocketSession;

@Component
public class MonitorHandler extends TextWebSocketHandler {
    @Autowired
    private Monitors monitors;

    @Override
    public void afterConnectionEstablished(WebSocketSession session) throws Exception {
        monitors.add(session);
        session.sendMessage(new TextMessage("ready"));
    }

    @Override
    protected void handleTextMessage(WebSocketSession session, TextMessage message) throws Exception {
        session.sendMessage(new TextMessage("count " + monitors.closeCount(message.getPayload())));
    }

    @Override
    public void afterConnectionClosed(WebSocketSession session, CloseStatus status) throws Exception {
        monitors.remove(session);
    }
}
