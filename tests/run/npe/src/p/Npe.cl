entry p.Npe;

import coil.Logger;

@Logger
public class Npe {

    static Int lookup(String key) {
        if (key == "known") return 1;
        return null;
    }

    void main() {
        log.info("known + 1 = {}", lookup("known") + 1);
        Int total = lookup("unknown") * 2;
        log.info("not reached {}", total);
    }
}
