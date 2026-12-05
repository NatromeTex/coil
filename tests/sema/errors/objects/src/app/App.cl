entry app.App;

import coil.Getter;
import coil.Logger;
import coil.Setter;

class Node {
    Int value;
    Node next;
}

class Ping {
    Pong pong;
}

class Pong {
    Ping ping;
}

class Shape {
    private Shape(Int sides) {}
    static Shape triangle() { return new Shape(3); }
}

class Chain {
    Chain() { this(1); }
    Chain(Int a) { this(); }
    Chain(String s) {
        Int x = 1;
        this(x);
    }
}

class Finals {
    final Int id;
    final Int other;
    static final Int LIMIT;

    Finals(Int id) {
        this.id = id;
        this.other = 2;
    }

    Finals() {
        this.id = 0;
    }

    Finals(String s) {
        this(1);
        this.id = 5;
    }

    void reset() {
        id = 0;
    }
}

class Bad {
    static Bad(Int x) {}
    Bad(Int y) {}
    Bad(Int z) {}
    Int toString() { return 1; }
    @Getter void m() {}
    @Setter(AccessLevel.PRIVATE) Int a;
    @Getter(Level.PRIVATE) Int b;
    @Setter final Int c = 1;
}

@Logger
public class App {
    App(Int port) {}

    void main() {
        Node n = new Node(1);
        Shape s = new Shape(4);
        Int i = new Int();
        Logger l = new Logger();
        App a = this;
        Ping p = new Ping();
        Boolean same = p == n;
        Node<Int> typed = null;
        this(1);
    }

    static void helper() {
        App me = this;
    }
}
