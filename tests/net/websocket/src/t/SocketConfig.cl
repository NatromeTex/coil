module t;

import coil.boot.Autowired;
import coil.boot.Configuration;
import coil.web.socket.WebSocketConfigurer;
import coil.web.socket.WebSocketHandlerRegistry;

@Configuration
public class SocketConfig implements WebSocketConfigurer {
    @Autowired
    private EchoHandler echo;

    @Autowired
    private MonitorHandler monitor;

    @Autowired
    private Interceptor interceptor;

    @Override
    public void registerWebSocketHandlers(WebSocketHandlerRegistry registry) {
        registry.addHandler(echo, "/echo", "/room/*", "/secure/echo").addInterceptors(interceptor);
        registry.addHandler(monitor, "/monitor");
    }
}
