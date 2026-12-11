entry h.Main;

import h.other.Vault;

interface Shape {
    Double area();

    Double broken() {
        return 1.0;
    }
}

interface Left {
    default String hi() {
        return "left";
    }
}

interface Right {
    default String hi() {
        return "right";
    }
}

class Both implements Left, Right {}

final class Sealed {}

class Child extends Sealed {}

class NotAnInterface {}

class Wrong implements NotAnInterface {}

class Wrong2 extends Shape {}

class CycleA extends CycleB {}

class CycleB extends CycleA {}

abstract class Animal {
    abstract String sound();

    final String kind() {
        return "animal";
    }

    public String name() {
        return "animal";
    }

    Int legs() {
        return 4;
    }
}

class Dog extends Animal {}

class Cat extends Animal {
    String sound() {
        return "meow";
    }

    String kind() {
        return "cat";
    }

    String name() {
        return "cat";
    }

    String legs() {
        return "four";
    }

    @Override
    void purr() {}

    static String sound2() {
        return "";
    }
}

class Plain {
    abstract void nope();

    void noBody();
}

class NeedsArgs {
    NeedsArgs(Int x) {}
}

class Sub extends NeedsArgs {}

class Sub2 extends NeedsArgs {
    Sub2() {
        Int y = 1;
        super(y);
    }
}

class Thief {
    Int steal(Vault v) {
        return v.secret + v.peek();
    }
}

class Heir extends Vault {
    Int inherit() {
        return secret + peek();
    }
}

class Main {
    void main() {
        Animal a = new Animal();
        Shape s = new Shape();
        Object o = "text";
        Boolean b1 = o instanceof Cat c && c.sound() == "x";
        String bad = c.sound();
        Int n = 5;
        Boolean b2 = n instanceof String;
        String t = (String) n;
        Cat cat = (Cat) "x";
        Shape fromCat = (Shape) new Sealed();
        Int i = (Int) "7";
        if (!(o instanceof Cat kitty)) {
            return;
        }
        String ok = kitty.sound();
        Cat dup = null;
        if (o instanceof Cat dup) {}
        super.legs();
    }
}
