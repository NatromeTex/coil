entry x.Main;

import coil.Logger;
import coil.lang.IOException;
import coil.util.List;
import coil.util.Map;

interface Task {
    String run(Int n) throws IOException;
}

interface Quiet {
    Int get();
}

@Logger
public class Main {
    private static Int parsed = safeParse("12x");

    // runs before main(), and catches a runtime error
    static Int safeParse(String s) {
        try {
            return Int.parseInt(s);
        } catch (NumberFormatException e) {
            return -1;
        }
    }

    static void load(String key) throws ConfigException {
        try {
            if (key.isEmpty()) throw new IllegalArgumentException("empty key");
            read(key);
        } catch (IOException e) {
            throw new ConfigException(key, e);
        }
    }

    static void read(String key) throws IOException {
        if (key.equals("missing")) throw new FileNotFoundException("no file");
        if (key.equals("io")) throw new IOException();
    }

    static String kind(Int n) {
        try {
            if (n == 0) throw 7;
            if (n == 1) throw "text";
            if (n == 2) throw 2.5;
            if (n == 3) throw 'c';
            if (n == 4) throw true;
            if (n == 5) throw new Busy();
            if (n == 6) throw new StringIndexOutOfBoundsException("s");
            if (n == 7) throw new AssertionError("impossible");
            return "nothing";
        } catch (Int e) {
            return "Int " + (e + 1);
        } catch (String e) {
            return "String " + e.length();
        } catch (Double | Char e) {
            return "value " + e;
        } catch (Retryable e) {
            return e.getMessage() + " wait " + e.delay();
        } catch (IndexOutOfBoundsException e) {
            return "index: " + e;
        } catch (Throwable e) {
            return "throwable: " + e;
        } catch (Object e) {
            return "object " + e;
        }
    }

    // every path returns or throws
    static Int always(Int n) {
        while (true) {
            try {
                if (n > 3) throw new IllegalStateException("big");
                return n;
            } catch (IllegalStateException e) {
                n = n - 3;
            }
        }
    }

    static Int pick(Boolean b) {
        if (b) {
            return 1;
        } else {
            throw new UnsupportedOperationException();
        }
    }

    // rethrowing e can throw only what the try block can
    static void relay(String key) throws IOException {
        try {
            read(key);
        } catch (Exception e) {
            log.info("relay {}", e);
            throw e;
        }
    }

    static void runtime() {
        Map<String, Int> m = Map.of("a", 1);
        List<Int> xs = List.of(1, 2);
        for (Int i = 0; i < 7; i = i + 1) {
            try {
                if (i == 0) log.info("{}", m.get("b") + 1);
                if (i == 1) log.info("{}", xs.get(5));
                if (i == 2) log.info("{}", 1 / (i - 2));
                if (i == 3) {
                    Object o = "str";
                    Int n = (Int) o;
                    log.info("{}", n);
                }
                if (i == 4) {
                    RuntimeException none = null;
                    throw none;
                }
                if (i == 5) {
                    List<Int> ys = new List<>();
                    ys.add(1);
                    ys.add(2);
                    for (Int y : ys) ys.add(y);
                }
                if (i == 6) log.info("{}", Int.parseInt("zz"));
            } catch (NullPointerException | ArithmeticException e) {
                log.info("{}: {} (runtime: {})", i, e.getMessage(), e instanceof RuntimeException);
            } catch (RuntimeException e) {
                log.info("{}: {}", i, e);
            }
        }
    }

    void main() {
        log.info("static {}", parsed);

        for (String key : List.of("ok", "missing", "io", "")) {
            try {
                load(key);
                log.info("loaded {}", key);
            } catch (ConfigException e) {
                Throwable cause = e.getCause();
                log.info("{} | key {} | cause {} | is FNF {}", e, e.getKey(), cause, cause instanceof FileNotFoundException);
            } catch (IllegalArgumentException e) {
                log.info("{}", e);
            }
        }

        for (Int i = 0; i < 9; i = i + 1) log.info("kind {}: {}", i, kind(i));
        log.info("always {}", always(8));

        try {
            pick(false);
        } catch (RuntimeException e) {
            log.info("{} / {}", e, e.getMessage());
        }

        try {
            relay("missing");
        } catch (FileNotFoundException e) {
            log.info("not found: {}", e.getMessage());
        } catch (IOException e) {
            log.info("other: {}", e);
        }

        // the object keeps its class through variables of its superclasses
        try {
            RuntimeException r = new UserNotFound(5);
            throw r;
        } catch (HttpException e) {
            log.info("{} {} {} {}", e.getStatus(), e.where(), e, e.httpCode());
            if (e instanceof DomainException d) log.info("{} / {}", d.describe(), d.getMessage());
            if (e instanceof NotFound n) log.info("{}", n.where());
        }
        try {
            throw new Teapot();
        } catch (DomainException e) {
            log.info("{} {} {}", e.describe(), e.where(), e);
        }

        try {
            throw new Silent();
        } catch (Silent e) {
            log.info("{}", e);
        }

        runtime();

        // rethrow out of a nested try, past clauses that do not match
        try {
            try {
                throw new NotFound("page");
            } catch (NumberFormatException e) {
                log.info("wrong clause");
            } catch (NotFound e) {
                log.info("inner {}", e.getMessage());
                throw new IllegalStateException("wrapped", e);
            }
        } catch (IllegalStateException e) {
            log.info("outer {} <- {}", e, e.getCause());
        }

        // a lambda may throw what its interface declares
        Task t = n -> {
            if (n > 1) throw new IOException("n = " + n);
            return "n is " + n;
        };
        for (Int i = 1; i < 3; i = i + 1) {
            try {
                log.info("{}", t.run(i));
            } catch (IOException e) {
                log.info("{}", e);
            }
        }
        Quiet q = () -> {
            try {
                read("io");
                return 1;
            } catch (IOException e) {
                return 2;
            }
        };
        log.info("quiet {}", q.get());

        // catch (Object e) catches everything, and rethrows it as it was
        try {
            try {
                throw 42;
            } catch (Object e) {
                log.info("anything: {}", e);
                throw e;
            }
        } catch (Int e) {
            log.info("still an Int: {}", e);
        }

        new ConfigException("k", new NotFound("file")).printStackTrace();
    }
}
