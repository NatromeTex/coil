class Outer {
    Int n;

    class Inner {
        Int get() { return Outer.this.n; }
    }

    Inner make(Outer o) {
        return o.new Inner();
    }
}
