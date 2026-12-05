entry g.Main;

import coil.boot.Application;
import coil.boot.CoilApplication;
import coil.boot.Value;
import coil.boot.PostConstruct;
import coil.boot.PreDestroy;
import coil.util.List;
import coil.util.Map;

@Application(scan = "x")
public class Main {
    static String dynamic = "x";

    @Value("${a}") static Int s;
    @Value("${a}") final Int f = 1;
    @Value("${a}") Map<String, Int> m;
    @Value(dynamic) String d;
    @Value(5) String n;
    @Value String noarg;
    @Value("${a}") @Value("${b}") String twice;
    @PostConstruct Int onField;

    @PostConstruct static void a() {}
    @PostConstruct void b(Int x) {}
    @PreDestroy(1) void c() {}
    @Value("${x}") void onMethod() {}

    static void main() {
        CoilApplication.run(Plain.class);
        CoilApplication.run(Int.class);
        CoilApplication.run(List.class);
        Class<Int> ci = null;
        Class<Plain> p = Missing.class;
        Class<Plain> q = Main.class;
        Int k = Main.class;
    }
}

class Plain {
    @Value("${a}") String x;
    @PreDestroy void z() {}
}

@Application
class NoCtor {
    NoCtor(Int x) {}
}

@PostConstruct
class OnClass {}
