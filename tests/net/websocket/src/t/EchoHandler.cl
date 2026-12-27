module t;

import coil.boot.Autowired;
import coil.boot.Component;
import coil.boot.TaskScheduler;
import coil.lang.Exception;
import coil.lang.IOException;
import coil.lang.IllegalStateException;
import coil.lang.RuntimeException;
import coil.lang.SessionLimitExceededException;
import coil.util.Instant;
import coil.web.socket.CloseStatus;
import coil.web.socket.ConcurrentWebSocketSessionDecorator;
import coil.web.socket.PingMessage;
import coil.web.socket.PongMessage;
import coil.web.socket.TextMessage;
import coil.web.socket.TextWebSocketHandler;
import coil.web.socket.WebSocketSession;

@Component
public class EchoHandler extends TextWebSocketHandler {
    @Autowired
    private Monitors monitors;

    @Autowired
    private Sender sender;

    @Autowired
    private TaskScheduler scheduler;

    private String tag(WebSocketSession session) {
        String uri = session.getUri();
        Int at = uri.indexOf("tag=");
        return at < 0 ? "-" : uri.substring(at + 4);
    }

    @Override
    public void afterConnectionEstablished(WebSocketSession session) throws Exception {
        if (tag(session).equals("throws-early")) throw new RuntimeException("not today");
        if (tag(session).equals("greeted")) session.sendMessage(new TextMessage("hello"));
    }

    @Override
    protected void handleTextMessage(WebSocketSession session, TextMessage message) throws Exception {
        String text = message.getPayload();
        Int colon = text.indexOf(":");
        String command = colon < 0 ? text : text.substring(0, colon);
        String argument = colon < 0 ? "" : text.substring(colon + 1);
        if (command.equals("info")) {
            session.sendMessage(new TextMessage(session.getUri() + " " + session.getAttributes().get("user") + " "
                + (session.getPrincipal() == null ? "nobody" : session.getPrincipal().getName()) + " " + session.getRemoteAddress() + " "
                + session.getHandshakeHeader("x-test") + " " + session.getAcceptedProtocol() + " " + session.isOpen()));
        } else if (command.equals("length")) {
            session.sendMessage(new TextMessage("" + message.getPayloadLength()));
        } else if (command.equals("limit")) {
            session.setTextMessageSizeLimit(Int.parseInt(argument));
            session.sendMessage(new TextMessage("limit " + session.getTextMessageSizeLimit()));
        } else if (command.equals("burst")) {
            for (Int i = 0; i < Int.parseInt(argument); i++) session.sendMessage(new TextMessage("burst " + i));
        } else if (command.equals("threads")) {
            for (Int t = 0; t < 4; t++) sender.send(session, t, Int.parseInt(argument));
        } else if (command.equals("close")) {
            session.close(new CloseStatus(Int.parseInt(argument), "as asked"));
            session.close(); // does nothing now
            monitors.tell("open after close: " + session.isOpen());
            try {
                session.sendMessage(new TextMessage("too late"));
            } catch (IllegalStateException e) {
                monitors.tell("refused: " + e.getMessage());
            }
        } else if (command.equals("later")) {
            scheduler.schedule(() -> {
                try {
                    session.sendMessage(new TextMessage("from the scheduler"));
                    session.close(CloseStatus.NORMAL.withReason("scheduled"));
                } catch (IOException e) {
                    monitors.tell("failed " + e.getMessage());
                }
            }, Instant.now());
        } else if (command.equals("throw")) {
            throw new RuntimeException("thrown on purpose");
        } else if (command.equals("ping")) {
            session.sendMessage(new PingMessage(argument));
        } else if (command.equals("terminate") || command.equals("drop")) {
            flood(session, command.equals("drop"), Int.parseInt(argument));
        } else if (command.equals("stuck")) {
            // A plain session: the sender waits, as with Tomcat, until it gives up.
            sender.flood(session, tag(session));
        } else {
            session.sendMessage(message);
        }
    }

    // Far more than the client, which doesn't read, takes: a decorator never waits.
    private void flood(WebSocketSession session, Boolean drop, Int count) throws Exception {
        ConcurrentWebSocketSessionDecorator slow = new ConcurrentWebSocketSessionDecorator(session, 600000, 200000,
            drop ? ConcurrentWebSocketSessionDecorator.OverflowStrategy.DROP
                 : ConcurrentWebSocketSessionDecorator.OverflowStrategy.TERMINATE);
        String filler = "x".repeat(8000);
        String result = "sent all";
        try {
            for (Int i = 0; i < count; i++) slow.sendMessage(new TextMessage(i + " " + filler));
            slow.sendMessage(new TextMessage("last"));
        } catch (SessionLimitExceededException e) {
            result = "limit exceeded";
        }
        monitors.tell("flooded " + result + ", buffer within limit " + (slow.getBufferSize() <= 200000));
    }

    @Override
    protected void handlePongMessage(WebSocketSession session, PongMessage message) throws Exception {
        session.sendMessage(new TextMessage("pong " + message.getPayload()));
    }

    @Override
    public void handleTransportError(WebSocketSession session, Exception exception) throws Exception {
        monitors.tell("error " + tag(session) + " " + exception);
    }

    @Override
    public void afterConnectionClosed(WebSocketSession session, CloseStatus status) throws Exception {
        monitors.closed(tag(session), status);
    }
}
