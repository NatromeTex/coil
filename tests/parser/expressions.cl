class Expressions {
    void exprs() {
        x = 1 + 2 * 3 - 4 / 5 % 6;
        x = a - b - c;
        x = (a + b) * c;
        x = !done && a < b || c >= d && e != f;
        x = -y + -(z);
        a = b = c;
        x = a.b.c(1, "two", '3', 4.5, true, false, null);
        x = items[i + 1];
        x = new List<String>();
        x = new Pair<String, List<Int>>(k, v);
        x = Foo.class;
        x = pkg.Foo.class;
        log.info("value: " + compute(a)(b).field);
        run();
    }
}
