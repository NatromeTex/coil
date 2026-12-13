entry a.Main;

import coil.lang.IOException;
import coil.util.List;

class Oops extends Exception {
    protected Int code = 1;
    public Oops(String m) { super(m); }
    public Int level() { return 1; }
}

class Bad extends RuntimeException {
    protected Int code = 2;
    public Bad() {}
    public Int level() { return 2; }
}

class Plain {}
class Other {}

// clashes: code, level(); Oops has no no-argument constructor
class Both extends Oops, Bad {}

class TwoPlain extends Plain, Other {}
class Mixed extends Bad, Plain {}
class Twice extends Bad, Bad {}
class Generic<T> extends Exception {}

class WrongSuper extends Bad, IllegalStateException {
    public WrongSuper() {
        super();
        Bad.super();
        Plain.super();
    }
    Int f() { return Plain.super.hashCode(); }
}

interface Reader {
    String read() throws IOException;
    Int size();
}

class FileReader implements Reader {
    public String read() throws FileNotFoundException, Oops { return ""; }
    public Int size() throws Oops { return 1; }
    public String toString() throws Oops { return ""; }
}

class Risky {
    private Int n = load();
    static Int load() throws IOException { return 1; }
    public Risky() throws IOException {}
}

class Child extends Risky {}

class Child2 extends Risky {
    public Child2() {}
}

public class Main {
    static void io() throws IOException { throw new IOException("x"); }
    static void wrong() throws Int, Plain, String {}

    void unhandled() {
        io();
        throw new Oops("a");
    }

    void partly() {
        try {
            io();
            new Risky();
            throw new Oops("a");
        } catch (Oops e) {
            throw e;
        }
    }

    void clauses() {
        try {
            io();
        } catch (Exception e) {
        } catch (IOException e) {
        } catch (Int | IllegalStateException | RuntimeException e) {
        } catch (Plain e) {
        } catch (List<Int> e) {
        } catch (Missing e) {
        }
        try {
            io();
        } catch (Oops | IOException e) {
            e = null;
        }
        try {
            clauses();
        } catch (Oops e) {
        } catch (Exception e) {
        } catch (Object e) {
        } catch (Throwable e) {
        } catch (Int e) {
        }
    }

    void values(Object o) {
        throw new Plain();
    }

    void object(Object o) {
        throw o;
    }

    void jumps() {
        break;
        while (true) {
            Runnable r = () -> {
                continue;
            };
            break;
        }
        if (true) continue;
    }

    Int missing(Int n) {
        while (true) {
            if (n > 1) break;
        }
    }

    Int partial(Int n) {
        try {
            return 1;
        } catch (RuntimeException e) {
        }
    }

    void lambdas() {
        Runnable r = () -> io();
        Reader ok = null;
        Runnable m = Main::io;
    }

    void scope() {
        Int e = 1;
        try {
            Int inner = 2;
        } catch (RuntimeException e) {
        }
        inner = 3;
    }

    void main() {}
}
