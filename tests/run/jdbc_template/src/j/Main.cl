entry j.Main;

import coil.boot.Application;
import coil.boot.ApplicationContext;
import coil.boot.CoilApplication;

@Application
public class Main {
    static void main() {
        ApplicationContext ctx = CoilApplication.run(Main.class);
        ctx.getBean(Demo.class).run();
    }
}
