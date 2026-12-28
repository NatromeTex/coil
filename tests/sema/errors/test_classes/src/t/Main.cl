entry t.Main;

import coil.boot.Application;
import coil.boot.CoilApplication;
import coil.boot.Component;

@Application
public class Main {
    public static void main() {
        Int unused = 1;
        CoilApplication.run(Main.class);
    }
}

@Component
class Real {}

record Pair(Int a, Int b) {}
enum Color { RED }
class Box<T> {}
