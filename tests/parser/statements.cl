class Statements {
    Int stmts(Int n) {
        Int a = 1;
        final String s = "x";
        List<List<String>> nested = new List<List<String>>();
        Map<String, Int> m;
        if (a > 0) a = 0;
        if (a == 1) {
            a = 2;
        } else if (a == 2) {
            a = 3;
        } else {
            a = 4;
        }
        while (n > 0) n = n - 1;
        for (Int i = 0; i < 10; i = i + 1) {
            a = a + i;
        }
        for (a = 0; ; ) {
            return a;
        }
        for (;;) {}
        {
            { Int inner = 1; }
        }
        return a;
    }

    void early() {
        return;
    }
}
