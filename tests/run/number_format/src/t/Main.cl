entry t.Main;

import coil.Logger;

@Logger
public class Main {
    static void main() {
        log.info("ok: {}", Int.parseInt("+17"));
        log.info("not reached: {}", Int.parseInt("12abc"));
    }
}
