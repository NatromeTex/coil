module t;

import coil.boot.Component;
import coil.lang.IOException;
import coil.util.List;
import coil.util.Map;
import coil.web.socket.CloseStatus;
import coil.web.socket.ConcurrentWebSocketSessionDecorator;
import coil.web.socket.TextMessage;
import coil.web.socket.WebSocketSession;

// Sessions on /monitor hear what happens to the others, which the tests name
// with ?tag=.
@Component
public class Monitors {
    private Map<String, WebSocketSession> sessions = new Map<>();
    private Map<String, Int> closes = new Map<>();

    public void add(WebSocketSession session) {
        sessions.put(session.getId(), new ConcurrentWebSocketSessionDecorator(session, 30000, 1000000));
    }

    public void remove(WebSocketSession session) {
        sessions.remove(session.getId());
    }

    public void tell(String line) {
        for (WebSocketSession s : sessions.values()) {
            try {
                s.sendMessage(new TextMessage(line));
            } catch (IOException e) {
                sessions.remove(s.getId());
            }
        }
    }

    public void closed(String tag, CloseStatus status) {
        closes.put(tag, closes.getOrDefault(tag, 0) + 1);
        tell("closed " + tag + " " + status.getCode() + " " + status.getReason());
    }

    public Int closeCount(String tag) {
        return closes.getOrDefault(tag, 0);
    }
}
