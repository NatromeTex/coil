module h.shapes;

public class Rect extends Polygon {
    protected Double w;
    protected Double h;

    public Rect(Double w, Double h) {
        super(4, "rect");
        this.w = w;
        this.h = h;
    }

    public Double area() {
        return w * h;
    }

    @Override
    public Double perimeter() {
        return 2.0 * (w + h);
    }

    @Override
    public Boolean equals(Object o) {
        if (!(o instanceof Rect r)) {
            return false;
        }
        return w == r.w && h == r.h;
    }

    @Override
    public Int hashCode() {
        return 31;
    }
}
