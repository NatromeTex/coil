entry p.App;

import coil.boot.Application;
import coil.boot.CoilApplication;
import coil.web.RestController;
import coil.web.httpMethod.Get;

// No SecurityFilterChain: the settings are enough.
@Application
@RestController
public class App {
    static void main() {
        CoilApplication.run(App.class);
    }

    @Get("/")
    public String home() {
        return "home";
    }
}
