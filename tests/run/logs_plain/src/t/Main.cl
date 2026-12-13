entry t.Main;

import coil.Logger;

// Without an application, [logs] applies from the start of main.
@Logger
public class Main {
    void main() {
        log.info("console and file");
        log.error("again");
    }
}
