entry t.Main;

import coil.Logger;
import coil.boot.Application;
import coil.boot.ApplicationContext;
import coil.boot.CoilApplication;
import coil.util.List;

// Nothing is printed, except by the second run(), which turns the console on.
@Logger
@Application
public class Main {
    static void main(List<String> args) {
        log.info("before run");
        ApplicationContext first = CoilApplication.run(Main.class, args);
        log.info("to the file");
        first.close();
        args.add("--logs.console=true");
        args.add("--logs.file-name=build/logs-test/second.log");
        args.add("--logs.rotation=never");
        CoilApplication.run(Main.class, args);
        log.warn("to both");
    }
}
