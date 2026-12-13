entry l.Main;

import coil.Logger;
import coil.util.List;

@Logger
public class Main {
    static Int firstOver(List<Int> xs, Int limit) {
        for (Int x : xs) {
            if (x <= limit) continue;
            return x;
        }
        return -1;
    }

    // `while (true)` with a break does complete
    static Int countTo(Int n) {
        Int i = 0;
        while (true) {
            if (i == n) break;
            i = i + 1;
        }
        return i;
    }

    void main() {
        String s = "";
        for (Int i = 0; i < 10; i = i + 1) {
            if (i % 2 == 0) continue; // the update still runs
            if (i > 7) break;
            s = s + i;
        }
        log.info("for: {}", s);

        log.info("foreach: {}", firstOver(List.of(1, 5, 9), 4));
        log.info("while: {}", countTo(4));

        // the innermost loop only
        String grid = "";
        for (Int a = 0; a < 3; a = a + 1) {
            for (Int b : List.of(0, 1, 2)) {
                if (b > a) break;
                grid = grid + a + b + " ";
            }
        }
        log.info("nested: {}", grid);

        // out of try and catch blocks
        Int tries = 0;
        while (true) {
            tries = tries + 1;
            try {
                if (tries < 3) throw new IllegalStateException("not yet");
                break;
            } catch (IllegalStateException e) {
                if (tries == 1) continue;
                log.info("retry after {}", e.getMessage());
            }
        }
        log.info("tries: {}", tries);

        // a pattern variable after an early continue
        List<Object> mixed = new List<>();
        mixed.add("one");
        mixed.add(2);
        for (Object o : mixed) {
            if (!(o instanceof Int n)) continue;
            log.info("n {}", n + 1);
        }
    }
}
