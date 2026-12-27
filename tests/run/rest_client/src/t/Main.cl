entry t.Main;

import coil.boot.Application;
import coil.boot.ApplicationContext;
import coil.boot.CoilApplication;

@Application
public class Main {
    static void main() throws Exception {
        ApplicationContext context = CoilApplication.run(Main.class);
        context.getBean(Caller.class).run(context.getEnvironment().getProperty("local.server.port"));
        context.close();
    }
}
