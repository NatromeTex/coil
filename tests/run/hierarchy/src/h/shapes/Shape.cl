module h.shapes;

// An interface with an abstract method, a default method and a constant.
public interface Shape {
    Int SIDES_UNKNOWN = -1;

    Double area();

    default String describe() {
        return name() + " with area " + area();
    }

    String name();
}
