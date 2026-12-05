entry app.App;

public class App {
    Int count = 0;

    void instanceMethod() {}

    static void helper() {
        count = 1;
        instanceMethod();
    }

    void main() {
        helper();
        App.instanceMethod();
        Int v = App.count;
    }
}
