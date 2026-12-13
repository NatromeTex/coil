entry t.Main;

import bare.BareApp;
import coil.Logger;
import coil.boot.ApplicationContext;
import coil.boot.CoilApplication;
import coil.util.List;
import one.OneApp;
import two.TwoApp;

// Three applications on one database, as if a service were changed and
// started again.
@Logger
public class Main {

    static void attempt(String what, List<String> args) {
        try {
            CoilApplication.run(TwoApp.class, args).close();
            log.info("{}: started", what);
        } catch (RuntimeException e) {
            log.info("{}: {}", what, e.getMessage());
        }
    }

    static void main() {
        // No entities, and nothing in the database is touched.
        ApplicationContext bare = CoilApplication.run(BareApp.class);
        attempt("validate, no table", List.of("--database.ddl-auto=validate"));
        CoilApplication.run(OneApp.class).close();
        attempt("validate, old table", List.of("--database.ddl-auto=validate"));
        attempt("none", List.of("--database.ddl-auto=none"));
        attempt("update", List.of("--x=y"));
        attempt("again", List.of("--x=y"));
        attempt("validate", List.of("--database.ddl-auto=validate"));
        attempt("create", List.of("--database.ddl-auto=create"));
        attempt("no driver", List.of("--database.url=jdbc:h2:mem?password=secret"));
        bare.close();
    }
}
