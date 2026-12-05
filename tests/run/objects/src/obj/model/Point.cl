module obj.model;

import coil.Getter;
import coil.Setter;

// A value class from another package: overloaded and chained constructors,
// class-level accessors, and its own toString / equals / hashCode.
@Getter
@Setter
public class Point {
    private Int x;
    private Int y;
    private final String label = "pt";

    public Point() {
        this(0, 0);
    }

    public Point(Int x, Int y) {
        this.x = x;
        this.y = y;
    }

    public Point(Int both) {
        this(both, both);
    }

    public Point moved(Int dx, Int dy) {
        return new Point(x + dx, y + dy);
    }

    public void shift(Int dx) {
        x = x + dx;
    }

    public String toString() {
        return label + "(" + x + ", " + y + ")";
    }

    public Boolean equals(Point other) {
        if (other == null) return false;
        return x == other.getX() && y == other.getY();
    }

    public Int hashCode() {
        return 31 * x + y;
    }
}
