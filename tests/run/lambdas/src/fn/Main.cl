entry fn.Main;

import coil.Logger;
import coil.util.Comparator;
import coil.util.List;
import coil.util.Map;
import coil.util.Set;
import coil.util.function.BiFunction;
import coil.util.function.Consumer;
import coil.util.function.Function;
import coil.util.function.Predicate;
import coil.util.function.Supplier;

// A project functional interface.
interface RowMapper<T> {
    T mapRow(String row, Int index);
}

interface Check {
    Boolean ok(Int x);

    default Check and(Check other) {
        return x -> ok(x) && other.ok(x);
    }
}

class Person {
    String name;
    Int age;

    Person(String name, Int age) {
        this.name = name;
        this.age = age;
    }

    String getName() {
        return name;
    }

    Int getAge() {
        return age;
    }

    static Person parse(String row) {
        return new Person(row, row.length());
    }

    @Override
    public String toString() {
        return name + "(" + age + ")";
    }
}

class Counter {
    Int count = 0;

    // A lambda using `this`: it changes this object.
    Runnable incrementer() {
        return () -> count = count + 1;
    }

    void runTwice(Runnable r) {
        r.run();
        r.run();
    }
}

@Logger
class Main {
    static <T> List<T> query(List<String> rows, RowMapper<T> mapper) {
        List<T> out = new List<>();
        Int i = 0;
        for (String row : rows) {
            out.add(mapper.mapRow(row, i));
            i = i + 1;
        }
        return out;
    }

    static <T, R> List<R> mapAll(List<T> items, Function<T, R> f) {
        List<R> out = new List<>();
        for (T item : items) {
            out.add(f.apply(item));
        }
        return out;
    }

    static Int apply(Function<Int, Int> f, Int x) {
        return f.apply(x);
    }

    static Function<Int, Int> adder(Int n) {
        return x -> x + n;
    }

    static Int twice(Int x) {
        return x * 2;
    }

    String prefix = "item:";

    String tag(String s) {
        return prefix + s;
    }

    void main() {
        // Lambdas with expression and block bodies.
        Function<Int, Int> square = x -> x * x;
        Function<Int, Int> plusOne = (Int x) -> {
            Int y = x + 1;
            return y;
        };
        log.info("square " + square.apply(5) + " plusOne " + plusOne.apply(5));
        BiFunction<Int, Int, Int> add = (a, b) -> a + b;
        log.info("add " + add.apply(2, 3));
        Supplier<String> hello = () -> "hello";
        log.info("supplier " + hello.get());
        Predicate<String> empty = s -> s.isEmpty();
        log.info("predicate " + empty.test("") + " " + empty.negate().test(""));

        // Captured locals and returned lambdas.
        Int base = 10;
        Function<Int, Int> addBase = x -> x + base;
        log.info("captured " + addBase.apply(1) + " adder " + adder(5).apply(1) + " apply " + apply(x -> x - 1, 10));

        // Method references.
        Function<Int, Int> doubler = Main::twice;
        Function<String, Int> length = String::length;
        Function<String, Person> parse = Person::parse;
        Function<String, String> tagger = this::tag;
        Supplier<List<String>> fresh = List::new;
        log.info("refs " + doubler.apply(21) + " " + length.apply("four") + " " + parse.apply("zed") + " "
                 + tagger.apply("x") + " " + fresh.get().size());

        // Generic methods taking lambdas: type arguments from the lambda's result.
        List<String> rows = List.of("ann", "robert", "cy");
        List<Person> people = query(rows, (row, i) -> new Person(row, 20 + i));
        log.info("query " + people);
        List<Int> lengths = mapAll(rows, s -> s.length());
        log.info("mapAll " + lengths + " " + mapAll(people, Person::getName));

        // Library methods taking lambdas.
        List<Int> nums = List.of(5, 3, 8, 1);
        List<Int> copy = new List<>(nums);
        copy.sort((a, b) -> b - a);
        log.info("sort desc " + copy);
        Comparator<Person> byAge = (a, b) -> a.getAge() - b.getAge();
        people.sort(byAge.reversed());
        log.info("by age desc " + people);
        Comparator<Person> byName = (a, b) -> a.getName().compareTo(b.getName());
        people.sort(byAge.thenComparing(byName));
        log.info("then by name " + people);

        List<String> seen = new List<>();
        nums.forEach(n -> log.info("each " + n));
        copy.removeIf(n -> n % 2 == 0);
        log.info("removeIf " + copy);
        Set<String> names = new Set<>();
        names.add("x");
        names.add("yy");
        names.forEach(s -> log.info("set " + s));
        Map<String, Int> ages = new Map<>();
        ages.put("ann", 30);
        ages.put("bob", 41);
        ages.forEach((k, v) -> log.info(k + " is " + v));

        // `this` in lambdas: fields change on the object itself.
        Counter counter = new Counter();
        counter.runTwice(counter.incrementer());
        Runnable r = () -> prefix = prefix + "!";
        r.run();
        log.info("counter " + counter.count + " prefix " + prefix + " seen " + seen.size());

        // Interfaces' default methods returning lambdas.
        Check positive = x -> x > 0;
        Check small = x -> x < 10;
        Check both = positive.and(small);
        log.info("check " + both.ok(5) + " " + both.ok(50) + " " + both.ok(-1));

        // A lambda is an Object.
        Object o = square;
        log.info("instanceof " + (o instanceof Function<Int, Int>) + " " + (o == square) + " " + o.equals(o));

        Consumer<String> printer = s -> log.info("consumed " + s);
        printer.accept("done");
    }
}
