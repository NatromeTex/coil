entry x;

class Conditional {
    void exprs() {
        i++;
        --a.b.c;
        x = -i++ - --j;
        x = i+++j;
        x = (Int) ++i;
        x = (i)++;
        x = a || b ? c + 1 : d ? e : f;
        x = a ? b ? 1 : 2 : 3;
        x = a ? y -> y ? 1 : 2 : (b) ? (c) : X::new;
        x = a ? (Int) b : (Int) -c;
    }
}
