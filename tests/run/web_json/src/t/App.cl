entry t.App;

import coil.Logger;
import coil.boot.Application;
import coil.boot.CoilApplication;

@Logger
@Application
public class App {
    static void main() {
        CoilApplication.run(App.class);
        log.info("main returned");
    }
}
