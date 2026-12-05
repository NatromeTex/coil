entry app.App;

public class App {
    static final Int LIMIT = 3;
    final String name = "x";
    final Int missing;

    static void f(final Int p) {
        p = 2;
    }

    void main() {
        final Int x = 1;
        x = 2;
        LIMIT = 4;
        name = "y";
    }
}
