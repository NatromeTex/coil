entry app.App;

import coil.Logger;

@Logger
public class App {
    static void pick(Int a, Double b) {}
    static void pick(Double a, Int b) {}
    static void one(Int a) {}
    static void one(String a) {}
    static Int same(Int a) { return a; }
    static String same(Int b) { return ""; }
    void inst() {}
    void inst(Int a) {}

    static void helper() {
        inst(1);
    }

    void main() {
        pick(1, 2);
        one(true);
        one(null, 2);
        one(null);
        log.info();
        log.info(5, "x");
        log.info("{}", App);
    }
}
