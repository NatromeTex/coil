module t;

public record Point(Int x, Int y) {
    public Point {
        if (x < 0) {
            throw new IllegalArgumentException("x is negative");
        }
    }
}
