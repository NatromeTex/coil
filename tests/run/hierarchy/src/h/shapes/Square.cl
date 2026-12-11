module h.shapes;

public class Square extends Rect {
    public Square(Double side) {
        super(side, side);
    }

    @Override
    public String name() {
        return "square of " + w;
    }

    // super.m() calls the superclass's version.
    @Override
    public String describe() {
        return "[" + super.describe() + "]";
    }

    @Override
    public String toString() {
        return "Square<" + super.toString() + ">";
    }
}
