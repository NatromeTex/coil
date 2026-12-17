entry s.App;

import coil.boot.Application;
import coil.boot.CoilApplication;
import coil.boot.Service;
import coil.security.AuthenticationPrincipal;
import coil.security.EnableMethodSecurity;
import coil.security.EnableWebSecurity;
import coil.security.PreAuthorize;
import coil.security.Secured;
import coil.security.UserDetails;
import coil.web.RestController;
import coil.web.httpMethod.Get;
import coil.http.Request;
import coil.security.BCryptPasswordEncoder;

@Application
@EnableWebSecurity(debug = true)
@EnableMethodSecurity
public class App {
    static void main() {
        CoilApplication.run(App.class);
    }
}

@Service
class Notes {
    @PreAuthorize("#owner == authentication.name")
    public String of(String user) { return user; }

    @PreAuthorize("hasRole('A')")
    @Secured("ROLE_A")
    public String both() { return ""; }

    @PreAuthorize("isAuthenticated()")
    public static String shared() { return ""; }

    // Not checked: securedEnabled is off.
    @Secured("ROLE_A")
    public String secured() { return ""; }

    public String helper(@AuthenticationPrincipal UserDetails user) { return ""; }
}

// Not a component: nothing calls it through the container.
class Plain {
    @PreAuthorize("permitAll")
    public void run() {}
}

@RestController
class Web {
    @Get("/x")
    public String x(@AuthenticationPrincipal Int id, Request r) { return ""; }
}

@EnableMethodSecurity
class Second {}

class Encoder extends BCryptPasswordEncoder {}
