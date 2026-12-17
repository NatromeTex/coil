module t;

import coil.http.FilterChain;
import coil.http.Request;
import coil.http.Response;
import coil.web.OncePerRequestFilter;

// Runs in the security chain, before the login filter.
public class TraceFilter extends OncePerRequestFilter {
    @Override
    protected void doFilterInternal(Request request, Response response, FilterChain chain) {
        response.setHeader("X-Trace", request.getMethod() + " " + request.getRequestURI());
        chain.doFilter(request, response);
    }
}
