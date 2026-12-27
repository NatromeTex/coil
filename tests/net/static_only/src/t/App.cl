entry t.App;

import coil.boot.Application;
import coil.boot.CoilApplication;

// No controllers: the static folder alone starts the web server.
@Application
public class App {
    public static void main() {
        CoilApplication.run(App.class);
    }
}
