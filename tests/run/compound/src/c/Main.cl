entry c.Main;

import coil.Logger;
import coil.util.List;

@Logger
public class Main {
    static Int calls = 0;

    static Int next() {
        calls += 1;
        return calls;
    }

    static Counter make() {
        log.info("make {}", next());
        return new Counter();
    }

    static void main() {
        Int i = 7;
        i += 3;
        i -= 1;
        i *= 4;
        i /= 5;
        log.info("{}", i);
        i %= 4;
        log.info("{}", i);
        i *= 1.9; // back to an Int
        log.info("{}", i);
        Double d = 1;
        d += 1;
        d /= 4;
        Float f = 2.5;
        f -= 1;
        log.info("{} {}", d, f);
        String s = "a";
        s += 1;
        s += 'c';
        s += null;
        s += 1 + 2;
        log.info(s);
        Object o = "x";
        o += "y";
        log.info("{}", o);

        Int a = 1;
        Int b = a += 2;
        a += a += 1;
        log.info("{} {}", a, b);
        i = 5;
        i += next() * 10;
        log.info("{} {}", i, calls);

        Counter c = new Counter().add(2).add(3);
        Holder h = new Holder();
        h.next.n += c.n;
        Counter.total += h.next.n -= 1;
        log.info("{} {} {} {}", c.n, c.text, h.next.n, Counter.total);
        calls = 0;
        h.all.get(next()).n += 5;
        log.info("{} {} {}", calls, h.all.get(0).n, h.all.get(1).n);

        make().n += next(); // make() first, and once
        log.info("{}", calls);

        Int sum = 0;
        for (Int k = 0; k < 10; k += 3) sum += k;
        log.info("{}", sum);
        Runnable r = () -> calls += 100;
        r.run();
        log.info("{}", calls);
        Counter none = null;
        Int nothing;
        try {
            nothing += 1;
        } catch (NullPointerException e) {
            log.info("{}", e.getMessage());
        }
        try {
            i /= 0;
        } catch (ArithmeticException e) {
            log.info("{} {}", e.getMessage(), i);
        }
    }
}
