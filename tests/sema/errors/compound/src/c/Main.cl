entry c.Main;

import coil.Logger;
import coil.util.List;

@Logger
public class Main {
    static final Int MAX = 1;
    final Int once;

    Main() { once += 1; }

    static void main() {
        Int i = 1;
        i += "x";
        i -= true;
        Double d = 1;
        d %= 2;
        Boolean b = true;
        b += 1;
        String s = "";
        s -= "x";
        List<Int> l = new List<>();
        l += 1;
        MAX += 1;
        final Int k = 1;
        k *= 2;
        Runnable r = () -> i += 1;
        missing += 1;
        i += missing;
    }

    static Int next() { return 1; }
}
