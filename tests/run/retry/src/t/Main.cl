entry t.Main;

import coil.Logger;
import coil.boot.Application;
import coil.boot.ApplicationContext;
import coil.boot.CoilApplication;
import coil.util.List;

@Logger
@Application
public class Main {

    void main() {
        ApplicationContext app = CoilApplication.run(Main.class);
        Flaky flaky = app.getBean(Flaky.class);

        log.info("{}", flaky.succeedsOnThird("a"));
        log.info("{}", flaky.givesUp("b", 7));
        try {
            flaky.noRecovery();
        } catch (IllegalStateException e) {
            log.info("thrown: {}", e.getMessage());
        }
        try {
            flaky.notListed();
        } catch (IllegalArgumentException e) {
            log.info("thrown: {}", e.getMessage());
        }
        try {
            flaky.excluded();
        } catch (IllegalArgumentException e) {
            log.info("thrown: {}", e.getMessage());
        }
        flaky.nothing();
        log.info("{}", flaky.changesArgument(new Counter()));
        log.info("{}", flaky.locked());
        log.info("{}", flaky.call("http://127.0.0.1:1"));
        log.info("{}", flaky.later().join());
        try {
            app.getBean(Checked.class).save("");
        } catch (ConstraintViolationException e) {
            log.info("not saved");
        }
        log.info("{}", app.getBean(Checked.class).save("note"));
        app.close();
    }
}
