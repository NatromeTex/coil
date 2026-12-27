entry t.Main;

import coil.Logger;
import coil.boot.ApplicationContext;
import coil.boot.CoilApplication;
import coil.util.List;
import old.OldApp;
import shop.ShopApp;

// Tables from before the entities had constraints and indexes, and then the
// application, started on them.
@Logger
public class Main {

    static void start(String step) {
        try {
            CoilApplication.run(ShopApp.class, List.of("--step=" + step)).close();
        } catch (RuntimeException e) {
            // What follows is the database's own message.
            String why = e.getMessage();
            log.info("{}: {}", step, why.substring(0, why.indexOf(").") + 1));
        }
    }

    static void main() {
        // Keeps the in-memory database open between the applications.
        ApplicationContext old = CoilApplication.run(OldApp.class, List.of("--step=create"));
        start("duplicates");
        CoilApplication.run(OldApp.class, List.of("--step=repair")).close();
        start("save");
        start("again");
        start("validate");
        CoilApplication.run(OldApp.class, List.of("--step=drop")).close();
        old.close();
    }
}
