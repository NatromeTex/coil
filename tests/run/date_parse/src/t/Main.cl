entry t.Main;

import coil.Logger;
import coil.util.Date;

@Logger
public class Main {
    static void main() {
        log.info("ok: {}", Date.parse("2024-02-29"));
        log.info("not reached: {}", Date.parse("2023-02-29"));
    }
}
