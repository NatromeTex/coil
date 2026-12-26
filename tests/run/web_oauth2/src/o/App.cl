entry o.App;

import coil.Logger;
import coil.util.List;
import coil.boot.Application;
import coil.boot.ApplicationContext;
import coil.boot.CoilApplication;

@Application
@Logger
public class App {
    static String base = "";

    void main(List<String> args) {
        ApplicationContext ctx = CoilApplication.run(App.class, args);
        base = "http://127.0.0.1:" + ctx.getEnvironment().getProperty("local.server.port");
        log.info("The provider is ready");
    }
}
