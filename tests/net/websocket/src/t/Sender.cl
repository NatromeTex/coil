module t;

import coil.boot.Autowired;
import coil.boot.Async;
import coil.boot.Component;
import coil.lang.IOException;
import coil.web.socket.TextMessage;
import coil.web.socket.WebSocketSession;

@Component
public class Sender {
    @Autowired
    private Monitors monitors;

    @Async
    public void send(WebSocketSession session, Int thread, Int count) throws IOException {
        String filler = ("" + thread).repeat(3000);
        for (Int i = 0; i < count; i++) session.sendMessage(new TextMessage(thread + " " + i + " " + filler));
    }

    @Async
    public void flood(WebSocketSession session, String tag) {
        String filler = "x".repeat(100000);
        try {
            for (Int i = 0; i < 10000; i++) session.sendMessage(new TextMessage(filler));
            monitors.tell("stuck " + tag + " never blocked");
        } catch (IOException e) {
            monitors.tell("stuck " + tag + " gave up");
        }
    }
}
