module t;

public class Circle extends Shape {
    public Double radius;

    public Circle() {}

    public Circle(String color, Double radius) {
        super(color);
        this.radius = radius;
    }
}
