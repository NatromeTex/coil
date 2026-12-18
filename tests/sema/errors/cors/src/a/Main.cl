entry a.Main;

import coil.boot.Bean;
import coil.boot.Component;
import coil.boot.Configuration;
import coil.http.HttpMethod;
import coil.security.HttpSecurity;
import coil.security.SecurityFilterChain;
import coil.web.CorsConfiguration;
import coil.web.CorsConfigurationSource;
import coil.web.CrossOrigin;
import coil.web.RestController;
import coil.web.httpMethod.Get;

public class Main {
    static void main() {}
}

@Component
@CrossOrigin
class NotController {}

@RestController
class Api {
    @CrossOrigin(origins = 5, methods = "GET", maxAge = "long", allowCredentials = "yes", color = "red")
    @Get("/a")
    public String a() { return "a"; }

    @CrossOrigin(allowCredentials = "true")
    @Get("/b")
    public String b() { return "b"; }

    @CrossOrigin(origins = "*", allowCredentials = "true")
    @Get("/c")
    public String c() { return "c"; }

    @CrossOrigin(origins = "http://ok.example", allowCredentials = "true", methods = {HttpMethod.GET, HttpMethod.PUT})
    @Get("/d")
    public String d() { return "d"; }

    @CrossOrigin
    public String notHandler() { return "x"; }

    @CrossOrigin
    String field = "f";
}

@Configuration
class Security {
    @Bean
    public SecurityFilterChain chain(HttpSecurity http) throws Exception {
        http.cors(c -> c.configurationSource(request -> {
            CorsConfiguration config = new CorsConfiguration();
            config.addAllowedOrigin(request.getHeader("X-Allowed"));
            return config;
        }));
        return http.build();
    }
}
