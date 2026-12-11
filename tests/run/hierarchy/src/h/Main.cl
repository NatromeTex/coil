entry h.Main;

import coil.Logger;
import coil.util.List;
import coil.util.Map;
import h.shapes.Polygon;
import h.shapes.Rect;
import h.shapes.Shape;
import h.shapes.Square;

interface Named {
    String name();
}

interface Greeter extends Named {
    default String greet() {
        return "hello from " + name();
    }
}

class Circle implements Shape, Greeter {
    Double r;

    Circle(Double r) {
        this.r = r;
    }

    public Double area() {
        return 3.0 * r * r;
    }

    public String name() {
        return "circle";
    }
}

// Field initializers run after the superclass constructor, as in Java.
class Base {
    String trace = "base-field";

    Base() {
        trace = trace + ",base-ctor";
    }

    String who() {
        return "base";
    }

    String callWho() {
        return who();
    }
}

class Derived extends Base {
    String mine = "derived-field";

    Derived() {
        trace = trace + ",derived-ctor";
    }

    String who() {
        return "derived";
    }
}

// A recursive structure: fields of an interface type hold their object on
// the heap, so a class may reach itself through one.
interface Chain {
    Shape head();
    Chain rest();
}

class Node implements Chain {
    Shape shape;
    Chain next;

    Node(Shape shape, Chain next) {
        this.shape = shape;
        this.next = next;
    }

    public Shape head() {
        return shape;
    }

    public Chain rest() {
        return next;
    }
}

@Logger
class Main {
    static Double total(List<Shape> shapes) {
        Double sum = 0.0;
        for (Shape s : shapes) {
            sum = sum + s.area();
        }
        return sum;
    }

    static String kind(Object o) {
        if (o instanceof Square s) {
            return "square " + s.getSides();
        } else if (o instanceof Rect r && r.area() > 10.0) {
            return "big rect";
        } else if (o instanceof Shape) {
            return "shape";
        } else if (o instanceof String str) {
            return "string of " + str.length();
        } else if (o instanceof Int) {
            return "int";
        }
        return "other";
    }

    void main() {
        List<Shape> shapes = new List<>();
        shapes.add(new Rect(2.0, 3.0));
        shapes.add(new Square(2.0));
        shapes.add(new Circle(1.0));
        for (Shape s : shapes) {
            log.info(s.describe());
        }
        log.info("total = " + total(shapes));
        log.info("constant = " + Shape.SIDES_UNKNOWN);

        Polygon p = new Square(3.0);
        log.info(p.toString() + " perimeter " + p.perimeter() + " sides " + p.getSides());
        log.info("" + p);

        Greeter g = new Circle(2.0);
        log.info(g.greet());
        Named n = g;
        log.info(n.name());

        Derived d = new Derived();
        log.info(d.trace + " " + d.mine + " " + d.callWho());
        Base b = d;
        log.info(b.who() + " " + b.callWho());

        // instanceof patterns and casts
        log.info(kind(new Square(1.0)));
        log.info(kind(new Rect(5.0, 5.0)));
        log.info(kind(new Rect(1.0, 1.0)));
        log.info(kind(new Circle(1.0)));
        log.info(kind("abc"));
        log.info(kind(42));
        log.info(kind(null));

        Object o = new Rect(1.0, 2.0);
        Rect r = (Rect) o;
        log.info("cast " + r.area());
        // A cast in a receiver position works on the object itself.
        log.info("perimeter " + ((Polygon) o).perimeter());
        Object none = null;
        Rect stillNull = (Rect) none;
        log.info("null cast " + (stillNull == null));

        // equals(Object), hashCode and collections
        Rect a1 = new Rect(1.0, 2.0);
        Rect a2 = new Rect(1.0, 2.0);
        log.info("equals " + a1.equals(a2) + " " + a1.equals("x") + " same " + (a1 == a2));
        List<Rect> rects = new List<>();
        rects.add(a1);
        log.info("contains " + rects.contains(a2));
        Map<Shape, String> names = new Map<>();
        names.put(a1, "first");
        log.info("lookup " + names.get(a2));

        // Copies keep their class; a copy is a new object.
        Shape copy = shapes.get(1);
        log.info("copy " + copy.name() + " " + (copy == shapes.get(1)));

        // Object holds any value.
        Object anything = 5;
        log.info("object " + anything + " " + anything.equals(5) + " " + anything.hashCode());
        anything = "text";
        log.info("object " + anything.toString());
        List<Object> mixed = new List<>();
        mixed.add(1);
        mixed.add("two");
        mixed.add(new Circle(3.0));
        mixed.add(null);
        log.info("mixed size " + mixed.size() + " first " + mixed.get(0) + " " + mixed.get(1));

        Node chain = new Node(new Circle(1.0), new Node(new Square(1.0), null));
        log.info("chain " + chain.head().name() + " -> " + chain.rest().head().name() + " -> " + chain.rest().rest());

        Int i = (Int) 3.99;
        Int neg = (Int) -2.5;
        Double back = (Double) 7;
        Char c = (Char) 66;
        Int code = (Int) 'A';
        log.info("numeric " + i + " " + neg + " " + back + " " + c + " " + code);

        Object wrong = "not a rect";
        Rect boom = (Rect) wrong;
        log.info("unreachable " + boom);
    }
}
