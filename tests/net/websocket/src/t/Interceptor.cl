module t;

import coil.boot.Component;
import coil.http.Request;
import coil.http.Response;
import coil.lang.Exception;
import coil.web.socket.HandshakeInterceptor;
import coil.web.socket.WebSocketAttributes;
import coil.web.socket.WebSocketHandler;

@Component
public class Interceptor implements HandshakeInterceptor {
    public Boolean beforeHandshake(Request request, Response response, WebSocketHandler handler,
                                   WebSocketAttributes attributes) throws Exception {
        String user = request.getParameter("user");
        if (user != null && user.equals("nobody")) {
            response.setStatus(401);
            return false;
        }
        attributes.put("user", user);
        return true;
    }

    public void afterHandshake(Request request, Response response, WebSocketHandler handler, Exception exception)
            throws Exception {
    }
}
