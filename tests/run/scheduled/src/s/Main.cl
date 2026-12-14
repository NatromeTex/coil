entry s.Main;

import coil.boot.Application;
import coil.boot.CoilApplication;

// No web server, and no @EnableScheduling: the @Scheduled methods keep it running.
@Application
public class Main {
    static void main() {
        CoilApplication.run(Main.class);
    }
}
