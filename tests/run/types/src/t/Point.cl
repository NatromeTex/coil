module t;

import coil.util.Math;

public record Point(Int x, Int y) implements Comparable<Point> {
    public static final Point ORIGIN = new Point(0, 0);

    public Point {
        if (x < 0) throw new IllegalArgumentException("x < 0: " + x);
    }

    public Point(Int both) {
        this(both, both);
    }

    public Int distance() { return Math.abs(x) + Math.abs(y); }

    public Int compareTo(Point o) { return distance() - o.distance(); }
}
