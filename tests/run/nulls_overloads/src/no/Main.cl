entry no.Main;

import coil.Logger;

// Nullable values, overloading and log placeholders.
@Logger
public class Main {

    static String body;          // static field without initializer: null
    Int age;                     // instance field without initializer: null

    // Overloads by parameter count and type.
    static String show(Int v) { return "Int " + v; }
    static String show(Double v) { return "Double " + v; }
    static String show(String v) { return "String " + v; }
    static String show(Int a, Int b) { return "pair " + a + "," + b; }
    static String show(Double a, Int b) { return "mixed " + a + "," + b; }

    // Overloaded instance methods.
    String greet() { return greet("world"); }
    String greet(String who) { return "hello " + who; }

    static Int orDefault(Int v, Int fallback) {
        if (v == null) return fallback;
        return v;
    }

    static String maybe(Boolean give) {
        if (give) return "value";
        return null;
    }

    void main() {
        // Absent vs. zero
        Int received = 0;
        Int missing;
        log.info("received == null: {}, missing == null: {}", received == null, missing == null);
        log.info("orDefault: {} {}", orDefault(missing, 42), orDefault(received, 42));
        log.info("fields: body={} age={}", body, age);
        age = 30;
        body = "payload";
        log.info("set: body={} age={}", body, age);
        body = null;
        log.info("cleared: body={} isNull={}", body, body == null);

        // null prints as "null" and compares with ==
        String none = maybe(false);
        log.info("concat: " + none + " / " + maybe(true));
        log.info("eq: {} {} {} {}", none == null, null == none, maybe(true) != null, none == maybe(false));
        Int a = 5;
        Double b = 5.0;
        log.info("value eq: {} {}", a == b, a != 6);

        // Overload resolution: most specific wins, Int widens to Double
        log.info(show(1));
        log.info(show(1.5));
        log.info(show("s"));
        log.info(show(1, 2));
        log.info(show(1.5, 2));
        Float f = 2.5;
        log.info(show(f));
        log.info(greet());
        log.info(greet("coil"));

        // Placeholders
        log.info("no placeholders");
        log.info("{} + {} = {}", 2, 3, 2 + 3);
        log.info("missing arg: {} and {}", "one");
        log.info("extra args: {}", "one", "two");
        log.info("types: {} {} {} {}", 'c', true, 1.0E-7, null);
        log.warn("warn {}", 1);
        log.error("error {}", 2);
        log.debug("debug {}", 3);
    }
}
