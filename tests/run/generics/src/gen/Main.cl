entry gen.Main;

import coil.Logger;
import coil.util.List;
import coil.util.Map;

// A generic class.
class Box<T> {
    private T value;

    Box(T value) {
        this.value = value;
    }

    T get() {
        return value;
    }

    void set(T value) {
        this.value = value;
    }

    // A generic method of a generic class.
    <R> Box<R> map(Mapper<T, R> f) {
        return new Box<>(f.apply(value));
    }

    @Override
    public String toString() {
        return "Box(" + value + ")";
    }
}

// A generic interface.
interface Mapper<A, B> {
    B apply(A a);
}

class Length implements Mapper<String, Int> {
    public Int apply(String s) {
        return s.length();
    }
}

// Two type parameters, and a subclass that fixes one.
class Pair<K, V> {
    K key;
    V value;

    Pair(K key, V value) {
        this.key = key;
        this.value = value;
    }

    K getKey() {
        return key;
    }

    V getValue() {
        return value;
    }

    Pair<V, K> swap() {
        return new Pair<>(value, key);
    }

    @Override
    public String toString() {
        return "(" + key + ", " + value + ")";
    }
}

class Named<V> extends Pair<String, V> {
    Named(String name, V value) {
        super(name, value);
    }

    String label() {
        return getKey() + "=" + getValue();
    }
}

// Bounded type parameters.
interface Measured {
    Int size();
}

class Rope implements Measured, Comparable<Rope> {
    String text;

    Rope(String text) {
        this.text = text;
    }

    public Int size() {
        return text.length();
    }

    public Int compareTo(Rope other) {
        return size() - other.size();
    }

    @Override
    public String toString() {
        return text;
    }
}

class Shelf<T extends Measured> {
    List<T> items = new List<>();

    void put(T item) {
        items.add(item);
    }

    Int totalSize() {
        Int total = 0;
        for (T item : items) {
            total = total + item.size();
        }
        return total;
    }
}

// A generic stack built on a recursive structure through an interface.
interface Link<T> {
    T head();
}

class Cell<T> implements Link<T> {
    T item;
    Link<T> below;

    Cell(T item, Link<T> below) {
        this.item = item;
        this.below = below;
    }

    public T head() {
        return item;
    }
}

class Stack<T> {
    private Link<T> top;
    private Int count = 0;

    void push(T item) {
        top = new Cell<>(item, top);
        count = count + 1;
    }

    T peek() {
        if (top == null) {
            return null;
        }
        return top.head();
    }

    Int size() {
        return count;
    }
}

@Logger
class Main {
    // Generic static methods, with inference from the arguments.
    static <T> T first(List<T> items) {
        return items.get(0);
    }

    static <T> List<T> repeat(T item, Int times) {
        List<T> out = new List<>();
        for (Int i = 0; i < times; i = i + 1) {
            out.add(item);
        }
        return out;
    }

    static <T extends Comparable<T>> T max(List<T> items) {
        T best = items.get(0);
        for (T item : items) {
            if (item.compareTo(best) > 0) {
                best = item;
            }
        }
        return best;
    }

    static <K, V> Map<V, K> invert(Map<K, V> map) {
        Map<V, K> out = new Map<>();
        for (K key : map.keySet()) {
            out.put(map.get(key), key);
        }
        return out;
    }

    static String describe(Object o) {
        return o + " (" + o.hashCode() + ")";
    }

    void main() {
        Box<String> b = new Box<>("hello");
        log.info(b.get() + " " + b);
        b.set("world");
        Box<Int> len = b.map(new Length());
        log.info("mapped " + len + " " + (len.get() + 1));

        Box<Box<Int>> nested = new Box<>(new Box<>(7));
        log.info("nested " + nested.get().get());

        Pair<String, Int> p = new Pair<>("a", 1);
        Pair<Int, String> q = p.swap();
        log.info("pair " + p + " swapped " + q + " key+1 " + (q.getKey() + 1));
        Named<Double> n = new Named<>("pi", 3.14);
        log.info("named " + n.label() + " " + n.getValue());

        Shelf<Rope> shelf = new Shelf<>();
        shelf.put(new Rope("abc"));
        shelf.put(new Rope("de"));
        log.info("shelf " + shelf.totalSize());

        List<Rope> ropes = new List<>();
        ropes.add(new Rope("ccc"));
        ropes.add(new Rope("a"));
        ropes.add(new Rope("bb"));
        log.info("max " + max(ropes));
        ropes.sort();
        log.info("sorted " + ropes);

        List<Int> nums = List.of(3, 9, 4);
        log.info("first " + first(nums) + " max " + max(nums));
        List<String> xs = repeat("x", 3);
        log.info("repeat " + xs + " " + first(xs));

        Map<String, Int> ages = new Map<>();
        ages.put("ann", 30);
        ages.put("bob", 41);
        Map<Int, String> byAge = invert(ages);
        log.info("inverted " + byAge);

        Stack<String> stack = new Stack<>();
        log.info("empty peek " + stack.peek());
        stack.push("a");
        stack.push("b");
        log.info("stack " + stack.peek() + " size " + stack.size());

        log.info(describe(b) + " " + describe(42));
    }
}
