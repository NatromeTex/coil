entry t.App;

import admin.AdminApp;
import coil.Logger;
import coil.boot.Application;
import coil.boot.ApplicationContext;
import coil.boot.CoilApplication;

// Two web applications in one process, each with its own server.
@Logger
@Application
public class App {
    static void main() {
        ApplicationContext ctx = CoilApplication.run(App.class);
        log.info("App listening on port {}", ctx.getEnvironment().getProperty("local.server.port"));
        CoilApplication.run(AdminApp.class);
        log.info("main returned");
    }
}
