module p;

// Not a component, but shared by all requests.
public class Totals {
    static Int total = 0;

    static synchronized void add(Int n) {
        Int before = total;
        for (Int i = 0; i < 1000; i++) before += n;
        total = before;
    }

    static synchronized Int get() {
        return total;
    }
}
