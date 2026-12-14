entry c.Main;

import coil.Logger;
import coil.util.List;

@Logger
public class Main {
    static final Int MAX = 1;

    static void nothing() {}

    static void main() {
        Int i = 1;
        Boolean b = true;
        String s = "";
        final Int k = 1;
        Int a1 = i ? 1 : 2;
        Int a2 = b ? 1 : "x";
        Int a3 = b ? 1 : 2.5;
        String a4 = b ? 1 : 2;
        log.info("{}", b ? x -> 1 : null);
        log.info("{}", b ? nothing() : 1);
        log.info("{}", b ? missing : 1);
        Object o = "x";
        String a5 = o instanceof String t ? "no" : t;
        List<Int> l = b ? List.of("x") : null;
        Runnable r = b ? () -> nothing() : 5;
        s++;
        --b;
        k++;
        ++MAX;
        l++;
        missing--;
        Runnable q = () -> i++;
        nothing(b ? 1 : 2);
    }
}
