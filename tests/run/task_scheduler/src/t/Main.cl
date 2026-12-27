entry t.Main;

import coil.boot.Application;
import coil.boot.CoilApplication;
import coil.boot.ApplicationContext;

@Application
public class Main {
    static void main() throws Exception {
        ApplicationContext context = CoilApplication.run(Main.class);
        context.getBean(Driver.class).run();
        context.close();
        context.getBean(Timers.class).afterClose();
    }
}
