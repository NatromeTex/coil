module h;

import coil.boot.Component;
import coil.http.Request;
import coil.http.Response;
import coil.security.AuthenticationEntryPoint;

@Component
public class JsonEntryPoint implements AuthenticationEntryPoint {
    @Override
    public void commence(Request request, Response response, AuthenticationException e) {
        response.setStatus(401);
        response.setContentType("application/json");
        response.getWriter().write("{\"path\":\"" + request.getRequestURI() + "\",\"error\":\"" + e + "\"}");
    }
}
