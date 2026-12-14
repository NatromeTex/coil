entry c.Main;

import coil.Logger;
import coil.util.List;
import coil.util.function.Function;
import coil.util.function.Supplier;

@Logger
public class Main {
    static Int calls = 0;
    static Int next = 10;
    static Int first = next++;
    static String mode = first > 5 ? "high" : "low";
    Int field = 3;

    static Int call(Int n) {
        calls++;
        return n;
    }

    static <T> T pick(Boolean b, T x, T y) { return b ? x : y; }

    static String grade(Int n) { return n >= 90 ? "A" : n >= 80 ? "B" : n >= 70 ? "C" : "F"; }

    static Int size(List<Int> l) { return l.size(); }

    static String text(Object o) {
        return o instanceof Int i && i > 1 ? "int " + (i + 1) : !(o instanceof String s) ? "other" : s.toUpperCase();
    }

    Int step() { return this.field++ + ++field; }

    static void main() {
        log.info("{} {} {}", first, next, mode);

        // ++ and --
        Int i = 5;
        i++;
        ++i;
        i--;
        log.info("{} {} {} {} {}", i++, i, ++i, i--, --i);
        i = i++;
        log.info("{}", i);
        log.info("{} {}", i + i++, i++ * 2 - i--);
        log.info("{} {}", -i++, i - -1);
        Double d = 0.5;
        d++;
        Char c = 'a';
        c++;
        c += 2;
        log.info("{} {} {}", d, c, --c);
        for (Char k = 'x'; k <= 'z'; k++) log.info("{}", k);
        Main m = new Main();
        log.info("{} {}", m.step(), m.field);
        List<Main> all = List.of(new Main(), new Main());
        log.info("{} {} {}", all.get(call(1)).field++, all.get(1).field, calls);
        Int n = 3;
        while (n-- > 0) log.info("n {}", n);
        (n)++;
        log.info("{} {}", n, (Double) n++);
        Runnable r = () -> calls++;
        r.run();
        Supplier<Int> s = () -> calls++;
        log.info("{} {}", s.get(), calls);
        Int none = null;
        try {
            none++;
        } catch (NullPointerException e) {
            log.info("{}", e.getMessage());
        }

        // ?:
        log.info("{} {} {} {}", grade(95), grade(85), grade(75), grade(5));
        calls = 0;
        Int one = true ? call(1) : call(2);
        log.info("{} {}", one, calls);
        log.info("{}", call(1) + (calls > 1 ? call(2) : call(3)) * call(4));
        Object wide = one == 1 ? 1 : 2.5;
        Object mixed = one == 1 ? 1 : "x";
        Float f = one == 1 ? 1.5 : 2;
        Double dd = one == 1 ? 1 : 2;
        log.info("{} {} {} {}", wide, mixed, f, dd);
        Int nothing = one == 2 ? 1 : null;
        log.info("{} {}", nothing, one == 2 ? null : null);
        log.info("{} {}", one == 1 ? 1 : "x", one == 2 ? 'c' : 2);

        Dog dog = new Dog();
        Cat cat = new Cat();
        Animal a = one == 1 ? dog : cat;
        log.info("{} {}", a.sound(), (one == 2 ? dog : cat).sound());
        Dog other = new Dog();
        (one == 1 ? dog : other).rename("Rex");
        log.info("{} {} {}", dog.name, other.name, (one == 1 ? dog : other) == dog);
        (one == 1 ? dog : other).name += "!";
        log.info("{}", dog.name);
        List<Int> list = one == 2 ? List.of(1) : new List<>();
        log.info("{} {}", list.size(), size(one == 1 ? List.of(1, 2) : new List<>()));
        Function<Int, Int> g = one == 1 ? x -> x + 1 : x -> x * 100;
        Supplier<String> up = one == 1 ? "abc"::toUpperCase : () -> "no";
        log.info("{} {}", g.apply(4), up.get());
        log.info("{} {}", pick(true, "p", "q"), pick(false, 1, 2.5));
        log.info("{} {} {} {}", text(5), text(1), text("str"), text(null));
        if (one == 1 ? i > 0 : false) log.info("yes");
        one = one == 1 ? i = 7 : 0;
        log.info("{} {}", one, i);
        one += i > 5 ? 10 : 20;
        log.info("{}", one);
        Boolean unknown = null;
        try {
            log.info("{}", unknown ? 1 : 2);
        } catch (NullPointerException e) {
            log.info("{}", e.getMessage());
        }
        throw one > 0 ? new IllegalStateException("end") : new IllegalArgumentException("no");
    }
}
