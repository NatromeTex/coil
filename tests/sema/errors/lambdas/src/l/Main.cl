entry l.Main;

import coil.util.List;
import coil.util.function.BiFunction;
import coil.util.function.Function;
import coil.util.function.Supplier;

interface TwoMethods {
    void a();

    void b();
}

class Box<T extends Comparable<T>> {
    T value;

    static T make() {
        return null;
    }

    static Int count = 0;
}

class Holder {}

class Captures {
    Int base = 1;
    Supplier<Int> early = () -> base;
    static Supplier<Int> fine = () -> 2;
    Supplier<Int> alsoFine = () -> 3;

    Supplier<Int> handler;

    Captures() {
        Supplier<Int> s = this::getBase;
        Int used = s.get();
        handler = this::getBase;
    }

    Int getBase() {
        return base;
    }

    Supplier<Int> later() {
        return () -> base;
    }
}

class Base {
    <T> T pick(T a) {
        return a;
    }
}

class Derived extends Base {
    <T> T pick(T a) {
        return a;
    }
}

class Main {
    static <T> T first(List<T> xs) {
        return xs.get(0);
    }

    static <T extends Comparable<T>> T max(List<T> xs) {
        return xs.get(0);
    }

    void main() {
        Box<Holder> bad = null;
        Box<String, Int> two = null;
        Box<String> ok = null;

        TwoMethods t = () -> {};
        Function<Int, Int> wrongArity = (a, b) -> a;
        Object notFunctional = x -> x;
        Function<Int, Int> typed = (String s) -> 1;
        Function<Int, Int> noReturn = x -> {
            Int y = x;
        };
        Function<Int, String> badResult = x -> x + 1;

        Int counter = 0;
        Supplier<Int> reads = () -> counter;
        counter = 1;
        Int later = 0;
        later = 2;
        Supplier<Int> readsLater = () -> later;
        Supplier<Int> writes = () -> {
            Int z = 1;
            z = 2;
            return z;
        };

        Function<String, Int> missing = String::nope;
        BiFunction<Int, Int, Int> sum = Main::first;
        Int n = first(List.of("a"));
        Int x = 5;
        Function<Int, Int> shadow = x -> x;
        Runnable r = () -> 5;
        Int best = max(List.of(1, 2));
        Holder h = max(List.of(new Holder()));
    }
}
