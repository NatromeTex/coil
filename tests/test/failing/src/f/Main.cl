entry f.Main;

import coil.boot.Application;
import coil.boot.CoilApplication;
import coil.boot.Component;
import coil.boot.Profile;
import coil.boot.Value;
import coil.util.List;

@Application
public class Main {
    public static void main() { CoilApplication.run(Main.class); }
}

@Component
class Needs {
    @Value("${must.be.set}")
    private String value;
}

interface Store {
    String get(String key, List<Int> numbers);
}

@Component
@Profile("disk")
class DiskStore implements Store {
    public String get(String key, List<Int> numbers) { return "disk"; }
}

@Component
@Profile("!disk")
class MemoryStore implements Store {
    public String get(String key, List<Int> numbers) { return "memory"; }
}

class Point {
    Int x;
    List<Int> next = List.of();

    Point(Int x) { this.x = x; }
}

enum Color { RED, GREEN }

class Paint {
    private Point at = new Point(1);

    public Int use(Point p, List<Point> all, Color c) { return 1; }
    Point where() { return at; }
    public String toString() { return "Paint"; }
}
