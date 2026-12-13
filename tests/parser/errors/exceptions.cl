module p;

class A {
    void f() {
        try {
            g();
        } finally {
            g();
        }
        try {
            g();
        } catch (Exception e) {
            g();
        } finally {
            g();
        }
        try {
            g();
        }
        catch (Exception e) {}
        catch (Exception) {}
        g();
        catch (Exception e) {}
        throw;
        break outer;
        continue
        g();
    }
    void h() throws {}
    Int i = A.super;
}

class B extends {}
