entry a.Main;

import coil.boot.Component;
import coil.data.Entity;
import coil.util.function.Supplier;

public class Main {
    Int count = 0;

    class Inner {
        Int get() { return count; }
    }

    static class Nested {
        Int get() { return count; }

        Int outer() { return Main.this.count; }
    }

    @Component
    class Service {}

    @Entity
    class Row {}

    class Problem extends Exception {}

    static Main make() { return new Main(); }

    static void main() {
        Inner a = new Inner();
        Main m = new Main();
        Inner b = m.new Inner();
        Inner c = make().new Inner();
        Nested d = m.new Nested();
        Inner e = m.new Missing();
        Int f = 3;
        Inner g = f.new Inner();
        Main h = Main.this;
        Supplier<Int> s = new Supplier<Int>() {
            public Int get() { return count; }
        };
    }

    void fine() {
        Inner a = new Inner();
        Inner b = this.new Inner();
        Main same = Main.this;
        Inner c = new Inner() {};
    }
}

class Other extends Main.Inner {}

class Box<T> {
    class Item {}
}

class Zoo {
    class Animal {}
}

class Farm {
    class Cow extends Zoo.Animal {}
}
