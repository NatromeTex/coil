entry t.Main;

import coil.Logger;

@Logger
public class Main {
    static void main() {
        String s = "abc";
        log.info("ok: {}", s.substring(1, 3));
        log.info("not reached: {}", s.substring(2, 5));
    }
}
