entry obj.Main;

import coil.Logger;
import obj.model.Account;
import obj.model.Point;

// Objects are values: assignment, arguments and returns copy.
class Counter {
    Int count = 0;
    String name;
    Int doubled = count + 10; // initializers run in order, before the body

    Counter() {
        name = "anon";
    }

    Counter(String name) {
        this.name = name;
        count = doubled;
    }

    Counter bump() {
        count = count + 1;
        return this;
    }

    Counter self() {
        return this;
    }
}

class Pair {
    Counter left = new Counter("left");
    Counter right;
}

@Logger
public class Main {
    static Counter shared = new Counter("shared");
    Int seen = 0;

    static void bumpCopy(Counter c) {
        c.bump();
    }

    static Counter make(String name) {
        Counter c = new Counter(name);
        c.bump();
        return c;
    }

    void main() {
        // Constructors and initializers
        Counter a = new Counter();
        Counter b = new Counter("b");
        log.info("a: {} {} {}", a.name, a.count, a.doubled);
        log.info("b: {} {} {}", b.name, b.count, b.doubled);

        // Value semantics
        Counter c = a;
        c.bump();
        log.info("copy: a.count={} c.count={}", a.count, c.count);
        bumpCopy(a);
        log.info("argument copied: a.count={}", a.count);
        a.bump().bump();
        log.info("bump() returns a copy: a.count={}", a.count);
        Counter m = make("made");
        log.info("returned: {} {}", m.name, m.count);

        // Identity: == and the default equals()
        Counter same = a;
        log.info("a == a: {}, a == copy: {}, a.equals(a): {}, a.equals(copy): {}", a == a, a == same,
                 a.equals(a), a.equals(same));
        log.info("a.self() == a: {}, null: {} {}", a.self() == a, a == null, a.equals(null));

        // Default toString(): class name @ hex hashCode, stable per object
        Counter fresh = new Counter();
        String first = "" + fresh;
        log.info("default toString stable: {}", first == fresh.toString());
        log.info("default toString: {} hashCode: {}", first, fresh.hashCode());

        // Nested objects and member chains
        Pair p = new Pair();
        log.info("pair: {} {}", p.left.name, p.right == null);
        p.right = new Counter("right");
        p.right.bump();
        p.left.count = 42;
        log.info("pair: {} {} {}", p.left.count, p.right.name, p.right.count);
        Pair q = p;
        q.left.name = "changed";
        log.info("deep copy: {} {}", p.left.name, q.left.name);

        // Static object field and this in instance main
        shared.bump();
        log.info("shared: {} {}", shared.name, shared.count);
        this.seen = 1;
        log.info("this.seen: {}", seen);

        // A class from another package with its own toString/equals/hashCode
        Point origin = new Point();
        Point two = new Point(2);
        Point p34 = new Point(3, 4);
        log.info("points: {} {} {}", origin, two, p34);
        log.info("concat: " + p34.moved(1, 1));
        log.info("equals: {} {} {}", p34.equals(new Point(3, 4)), p34.equals(two), p34 == new Point(3, 4));
        log.info("hashCode: {}", p34.hashCode());
        p34.shift(10);
        p34.setY(-1);
        log.info("setters: {} x={} y={} label={}", p34, p34.getX(), p34.getY(), p34.getLabel());

        // Field-level accessors and access levels
        Account acc = new Account("ann", 100);
        Account other = new Account("bob");
        acc.setBalance(150);
        acc.setActive(false);
        log.info("account: {} {} {} {}", acc.getOwner(), acc.getBalance(), acc.isActive(), acc.isLocked());
        log.info("audits: {} other: {} {}", acc.getAudits(), other.getOwner(), other.getBalance());
        log.info("peek: {} created: {}", acc.peek(), Account.getCreated());

        // Objects in null checks
        Point none = null;
        log.info("none: {} {}", none, none == null);
    }
}
