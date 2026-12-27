entry t.App;

import coil.boot.Application;
import coil.boot.Bean;
import coil.boot.CoilApplication;
import coil.http.Filter;

@Application
public class App {
    public static void main() {
        CoilApplication.run(App.class);
    }

    @Bean
    Filter tag() {
        return (request, response, chain) -> {
            response.setHeader("X-Filter", "before");
            chain.doFilter(request, response);
            if (request.getRequestURI().equals("/res")) response.setHeader("X-Committed", "" + response.isCommitted());
        };
    }
}
