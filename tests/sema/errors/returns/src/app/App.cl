entry app.App;

public class App {
    static Int noReturn(Int x) {
        if (x > 0) {
            return 1;
        }
    }

    static void voidReturn() {
        return 5;
    }

    static Int emptyReturn() {
        return;
    }

    static Int wrongType() {
        return "s";
    }

    void main() {
        Int v = voidReturn();
    }
}
