module t;

import coil.Logger;

@Logger
public class Quiet {
    static void talk() {
        log.info("hidden: t.Quiet is at WARN");
        log.warn("Quiet warns");
    }
}
