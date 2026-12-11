module h.shapes;

// An abstract class implementing an interface, with a constructor,
// protected state and an abstract method of its own.
public abstract class Polygon implements Shape {
    protected Int sides;
    private String label;

    protected Polygon(Int sides, String label) {
        this.sides = sides;
        this.label = label;
    }

    public abstract Double perimeter();

    public String name() {
        return label + "/" + sides;
    }

    public Int getSides() {
        return sides;
    }

    @Override
    public String toString() {
        return "Polygon(" + name() + ")";
    }
}
