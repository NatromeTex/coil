entry t.Main;

public class Main {
    void main() {
        try {
            throw "plain text";
        } catch (Throwable e) {
            return; // a String is not a Throwable
        }
    }
}
