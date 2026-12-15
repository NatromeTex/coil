entry t.Main;

import coil.util.function.Supplier;

public class Main {
    enum Color {
        RED, GREEN;

        public Color() {}

        public static Color valueOf(String s) { return RED; }
    }

    record Point(Int x, Int y) {
        Int z;

        Point {
            if (x < 0) throw new IllegalArgumentException("x");
        }
    }

    record Bad(Int x) {
        void setX(Int v) { x = v; }
    }

    class Inner {}

    static class Holder {
        Holder {}
    }

    enum Empty {}

    static class Ext extends Color {}

    Int count = 0;

    static void main() {
        Color c = new Color();
        Int n = Color.RED;
        Point p = new Point(1);
        Main.Color g = Main.Color.BLUE;
        Supplier<Int> s = new Supplier<>() {
            public Int get() { return 1; }
        };
        Int local = 1;
        local = 2;
        Runnable r = new Runnable() {
            public void run() { Int q = local + count; }
        };
        Runnable r2 = new Runnable(5) {
            public void run() {}
        };
        Runnable missing = new Runnable() {
        };
    }
}
