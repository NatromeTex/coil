entry t.Main;

import coil.Logger;
import coil.util.List;
import coil.util.Map;
import coil.util.Set;
import coil.util.Comparator;
import coil.util.function.Supplier;

@Logger
public class Main {
    enum Size { SMALL, MEDIUM, LARGE }

    record Pair<A, B>(A first, B second) {
        Pair<B, A> swap() { return new Pair<>(second, first); }
    }

    static class Counter {
        private Int count = 0;
        static Int created = 0;

        Counter() { created++; }

        void add() { count++; }

        Int get() { return count; }
    }

    interface Shape {
        Double area();
    }

    static String describe(Size s) {
        return switch (s) {
            case SMALL -> "small";
            case MEDIUM -> "medium";
            case LARGE -> "large";
        };
    }

    static Int helper() { return 7; }

    static abstract class Greeter {
        protected String greeting;

        Greeter(String greeting) { this.greeting = greeting; }

        abstract String greet(String name);

        String twice(String name) { return greet(name) + " " + greet(name); }
    }

    Int base = 100;

    Int bump(Int n) { return base + n; }

    Supplier<Int> counterFrom(Int start) {
        return new Supplier<Int>() {
            Int calls = 0;

            @Override
            public Int get() {
                calls++;
                return bump(start) + calls;
            }
        };
    }

    static class Nested {
        static Int callOuter() { return helper() + Main.helper(); }
    }

    public static void main() {
        // enums
        Color c = Color.GREEN;
        log.info("{} {} {} {}", c, c.name(), c.ordinal(), c.hex());
        log.info("{} {}", c.next(), Color.BLUE.next());
        log.info("{} {}", Color.valueOf("RED"), Color.values().length);
        Color copy = c;
        log.info("{} {} {}", copy == Color.GREEN, copy.equals(Color.GREEN), copy == Color.RED);
        log.info("{} {}", Color.RED.compareTo(Color.BLUE), c.hashCode() == Color.GREEN.hashCode());
        for (Color each : Color.values()) log.info("{} {}", each.ordinal(), each);
        switch (c) {
            case RED -> log.info("red");
            case GREEN -> log.info("green");
            default -> log.info("other");
        }
        try {
            Color.valueOf("PURPLE");
        } catch (IllegalArgumentException e) {
            log.info("caught {}", e.getMessage());
        }
        List<Size> sizes = new List<>(List.of(Size.LARGE, Size.SMALL, Size.MEDIUM));
        sizes.sort();
        log.info("{} {}", sizes, describe(Size.MEDIUM));
        Map<Color, Int> counts = new Map<>();
        counts.put(Color.RED, 1);
        counts.put(Color.RED, counts.get(Color.RED) + 1);
        log.info("{}", counts);
        Color none = null;
        log.info("{} {}", none == null, none == Color.RED);

        // records
        Point p = new Point(3, 4);
        Point q = new Point(3, 4);
        log.info("{} {} {} {}", p, p.x(), p.y(), p.distance());
        log.info("{} {} {}", p.equals(q), p == q, p.hashCode() == q.hashCode());
        log.info("{} {}", new Point(2), Point.ORIGIN);
        Set<Point> points = new Set<>();
        points.add(p);
        points.add(q);
        log.info("{}", points.size());
        try {
            new Point(-1, 0);
        } catch (IllegalArgumentException e) {
            log.info("caught {}", e.getMessage());
        }
        List<Point> ps = new List<>(List.of(new Point(5, 5), new Point(1, 0), p));
        ps.sort();
        log.info("{}", ps);
        Pair<String, Int> pair = new Pair<>("a", 1);
        log.info("{} {}", pair, pair.swap());

        // nested classes
        Counter k = new Counter();
        k.add();
        k.add();
        new Counter();
        log.info("{} {} {}", k.get(), Counter.created, Main.Counter.created);
        log.info("{}", Nested.callOuter());
        Main.Size big = Main.Size.LARGE;
        log.info("{}", big);

        // anonymous classes
        String suffix = "!";
        Greeter hello = new Greeter("Hello") {
            @Override
            String greet(String name) { return greeting + ", " + name + suffix; }
        };
        log.info("{}", hello.twice("Ann"));
        List<String> names = new List<>(List.of("bob", "Al", "christine"));
        names.sort(new Comparator<String>() {
            @Override
            public Int compare(String a, String b) { return a.length() - b.length(); }
        });
        log.info("{}", names);
        Main m = new Main();
        Supplier<Int> s = m.counterFrom(5);
        log.info("{} {}", s.get(), s.get());
        Runnable r = new Runnable() {
            public void run() {
                Runnable inner = new Runnable() {
                    public void run() { log.info("inner {}", suffix); }
                };
                inner.run();
            }
        };
        r.run();
        Object anon = new Object() {
            public String toString() { return "custom"; }
        };
        log.info("{} {}", anon, anon.equals(anon));
    }
}
