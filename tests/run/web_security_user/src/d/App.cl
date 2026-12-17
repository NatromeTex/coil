entry d.App;

import coil.boot.Application;
import coil.boot.CoilApplication;
import coil.security.EnableWebSecurity;
import coil.web.RestController;
import coil.web.httpMethod.Get;
import coil.security.Principal;

// No security configuration: Spring Boot's defaults.
@Application
@EnableWebSecurity
@RestController
public class App {
    static void main() {
        CoilApplication.run(App.class);
    }

    @Get("/hello")
    public String hello(Principal user) {
        return "hello " + user.getName();
    }
}
