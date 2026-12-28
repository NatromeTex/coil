entry m.Main;

import coil.Getter;
import coil.Setter;
import coil.boot.Async;
import coil.boot.Component;
import coil.boot.Service;
import coil.boot.Value;
import coil.util.List;
import coil.util.Map;
import coil.util.Optional;

public class Main {
    public static void main() {}
}

record Pair(Int a, String b) {}

enum Level { LOW, HIGH }

class Base<T> {
    protected T last;

    public T remember(T value) {
        last = value;
        return value;
    }

    public String name() { return "base"; }
}

@Getter
@Setter
class Tree {
    private String label;
    private List<Tree> children = List.of();
    private Map<String, Pair> pairs = Map.of();
    private Level level = Level.LOW;

    static class Leaf {
        Double size;

        Leaf(Double size) { this.size = size; }
    }
}

class BigTree extends Tree {
    private Boolean big = true;

    BigTree(Boolean big) { this.big = big; }
}

interface Named {
    String name();

    default String title() { return "The " + name(); }
}

interface Finder<T> {
    Optional<T> find(String key);

    List<T> all(Int... ids);

    default T first(T other) { return other; }
}

class FastMachine extends Machine {
    FastMachine() { super(9); }

    public Int run() { return super.run() + 1; }
}

interface PairFinder extends Finder<Pair>, Named {}

@Service
@Getter
class Machine extends Base<Pair> implements Named, Finder<Pair> {
    private final Int size;
    private Int steps = 0;
    private Tree root = new Tree();

    public Machine(@Value("${machine.size:4}") Int size) { this.size = size; }

    public Optional<Pair> find(String key) { return Optional.empty(); }
    public List<Pair> all(Int... ids) { return List.of(); }

    public Int run() { return 1; }
    public Int run(Int times) { return times; }
    public String run(String how) { return how; }
    public Tree tree(Tree of) { return of; }
    public Tree.Leaf leaf(Tree.Leaf of) { return of; }
    public Int sum(Int... numbers) { return numbers.size(); }
    public <X> X same(X x) { return x; }
    public void reset() { steps = 0; }
    public Boolean ready() { return true; }
    public Char letter() { return 'x'; }
    public Map<String, Int> map() { return Map.of(); }
    protected Int guarded() { return 5; }
    public Int callsGuarded() { return guarded(); }
    public static Int fixed() { return 42; }

    @Async
    public void later(String s) { steps = steps + 1; }
}
