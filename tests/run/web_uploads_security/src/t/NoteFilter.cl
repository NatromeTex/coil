module t;

import coil.boot.Component;
import coil.http.FilterChain;
import coil.http.Request;
import coil.http.Response;
import coil.web.OncePerRequestFilter;

// Reading a parameter of a multipart body reads the body: after the security
// chain, as this filter is, only those let in get that far.
@Component
public class NoteFilter extends OncePerRequestFilter {
    @Override
    protected void doFilterInternal(Request request, Response response, FilterChain chain) {
        String note = request.getParameter("note");
        if (note != null) response.setHeader("X-Note", note);
        chain.doFilter(request, response);
    }
}
