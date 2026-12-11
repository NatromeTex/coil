module p;

public interface Shape<T extends Comparable<T> & Named> extends Base<T>, Other {
    Int SIDES = 4;

    Double area();

    default String describe() {
        return "shape";
    }

    static <U> U id(U u) {
        return u;
    }
}

public abstract class Polygon<K, V> extends Figure<K> implements Shape<V>, Named {
    protected abstract Int sides();

    Polygon(Int n) {
        super(n);
    }

    @Override
    public String toString() {
        return super.toString() + (String) value + ((Int) 3.5) + (-x);
    }

    void flow(Object o) {
        if (o instanceof Polygon<K, V> p && !(o instanceof final String s)) {
            Function<Int, Int> f = x -> x + 1;
            BiFunction<Int, Int, Int> g = (a, b) -> {
                return a + b;
            };
            Supplier<Int> h = () -> 1;
            Function<String, Int> typed = (String s2) -> s2.length();
            Function<String, Int> ref = String::length;
            Supplier<List<Int>> ctor = List::new;
            Runnable r = this::flow;
            Runnable sr = super::run;
            Int c = (count);
        }
    }
}
