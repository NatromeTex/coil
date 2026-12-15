module p;

public enum Color {
    RED("r"), GREEN("g");

    private final String code;

    Color(String code) { this.code = code; }
}

record Point(Int x, Int y) implements Comparable<Point> {
    Point {
        if (x < 0) throw new IllegalArgumentException("x");
    }

    static class Builder {}
}

class Uses {
    void run(Int[] xs, Int[][] grid) {
        var n = xs.length;
        Int[] ys = {1, 2};
        Int[][] zs = new Int[2][3];
        String[] ss = new String[] {"a"};
        xs[0] = ~xs[1] & 0b1010 | 0xf_f ^ 1_000 << 2 >> 1 >>> 3;
        Runnable r = new Runnable() {
            public void run() {}
        };
        do n--; while (n > 0);
        outer:
        for (Int x : xs) {
            switch (x) {
                case 1, 2 -> { break outer; }
                case 3 -> { continue outer; }
                default -> {}
            }
        }
        switch (n) {
            case 1:
                n = 2;
            default:
                break;
        }
        Int k = switch (n) {
            case 0 -> 1;
            default -> {
                yield 2;
            }
        };
        try (Res a = new Res(); Res b = new Res()) {
        }
    }
}
