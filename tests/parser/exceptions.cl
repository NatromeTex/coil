module p;

class Both extends A, b.B implements I {
    public Both(Int n) throws Oops {
        super(n);
        B.super(1, 2);
    }
    abstract void f() throws Oops, c.Other;
    Int g() {
        while (true) {
            try {
                if (a) break;
                continue;
            } catch (A | b.B e) {
                throw e;
            } catch (final Int e) {
                throw new Oops("x");
            }
        }
        return B.super.g();
    }
    Int finally = 1;
}
