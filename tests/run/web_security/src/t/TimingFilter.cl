module t;

import coil.boot.Component;
import coil.http.Filter;
import coil.http.FilterChain;
import coil.http.Request;
import coil.http.Response;

// A Filter bean: it runs after the security chain, around the handler.
@Component
public class TimingFilter implements Filter {
    public void doFilter(Request request, Response response, FilterChain chain) {
        if (request.getRequestURI().equals("/public/blocked")) {
            response.sendError(418);
            return;
        }
        chain.doFilter(request, response);
    }
}
