entry t.Main;

import coil.Logger;

@Logger
public class Main {
    static void main() {
        log.info("ok: {}", String.format("%d%%", 50));
        log.info("not reached: {}", String.format("%d", "fifty"));
    }
}
