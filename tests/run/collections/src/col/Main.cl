entry col.Main;

import coil.Logger;
import coil.util.Collection;
import coil.util.List;
import coil.util.Map;
import coil.util.Set;

class Tag {
    String name;

    Tag(String name) {
        this.name = name;
    }

    public String toString() { return "#" + name; }
    public Boolean equals(Tag other) { return other != null && name == other.name; }
    public Int hashCode() { return 7; }
}

// A class may hold collections of itself (a tree), since collections are
// not stored inline.
class TreeNode {
    String label;
    List<TreeNode> children = new List<>();

    TreeNode(String label) {
        this.label = label;
    }

    Int count() {
        Int n = 1;
        for (TreeNode c : children) {
            n = n + c.count();
        }
        return n;
    }
}

@Logger
public class Main {

    // Varargs: xs is a List<Int>; a fixed-arity overload wins when it fits.
    static Int sum(Int... xs) {
        Int total = 0;
        for (Int x : xs) {
            total = total + x;
        }
        return total;
    }

    static String sum(Int a, Int b) {
        return "fixed " + (a + b);
    }

    static String join(String sep, String... parts) {
        String out = "";
        for (Int i = 0; i < parts.size(); i = i + 1) {
            if (i > 0) out = out + sep;
            out = out + parts.get(i);
        }
        return out;
    }

    static Int total(Collection<Int> xs) {
        Int t = 0;
        for (Int x : xs) {
            t = t + x;
        }
        return t;
    }

    static List<String> words() {
        return List.of("delta", "alpha", "charlie", "bravo");
    }

    void main(Int argc, List<String> argv) {
        log.info("argc={} argv={}", argc, argv);

        // List basics
        List<String> names = new List<String>();
        names.add("coil");
        names.add("spring");
        names.add(0, "java");
        log.info("names={} size={} first={} empty={}", names, names.size(), names.get(0), names.isEmpty());
        log.info("set returns {} -> {}", names.set(1, "COIL"), names);
        log.info("remove returns {} -> {}", names.remove(2), names);
        log.info("contains={} indexOf={} lastIndexOf={}", names.contains("java"), names.indexOf("COIL"),
                 names.lastIndexOf("nope"));
        List<String> copy = names;
        copy.add("copy-only");
        log.info("value copy: {} vs {}", names, copy);
        log.info("== {} equals {} equals(copy) {}", names == copy, names.equals(new List<>(names)), names.equals(copy));

        // Diamond, List.of, addAll, subList, sort
        List<Int> nums = new List<>();
        nums.addAll(List.of(5, 3, 9, 1));
        nums.add(7);
        log.info("nums={} sub={}", nums, nums.subList(1, 3));
        nums.sort();
        log.info("sorted={} total={}", nums, total(nums));
        List<String> ws = words();
        ws.sort();
        log.info("words={}", ws);
        List<Double> ds = List.of(1, 2.5);
        log.info("widened={} hash={}", ds, List.of(1, 2, 3).hashCode());
        List<String> withNull = new List<>();
        withNull.add(null);
        withNull.add("x");
        log.info("nulls={} contains(null)={}", withNull, withNull.contains(null));

        // Nested generics
        List<List<Int>> grid = new List<>();
        grid.add(List.of(1, 2));
        grid.add(List.of(3));
        Int cells = 0;
        for (List<Int> row : grid) {
            cells = cells + row.size();
        }
        log.info("grid={} cells={}", grid, cells);

        // Set: insertion order, no duplicates
        Set<String> seen = new Set<>();
        log.info("add: {} {} {}", seen.add("b"), seen.add("a"), seen.add("b"));
        seen.addAll(List.of("c", "a"));
        log.info("seen={} size={} contains(a)={}", seen, seen.size(), seen.contains("a"));
        log.info("remove: {} {} -> {}", seen.remove("a"), seen.remove("zzz"), seen);
        log.info("set equality ignores order: {}", Set.of(1, 2, 3).equals(Set.of(3, 2, 1)));
        Set<Tag> tags = new Set<>();
        tags.add(new Tag("x"));
        tags.add(new Tag("y"));
        tags.add(new Tag("x"));
        log.info("tags={} contains #y: {}", tags, tags.contains(new Tag("y")));

        // Map: insertion order, null for missing keys
        Map<String, Int> ages = new Map<>();
        ages.put("ann", 31);
        ages.put("bob", 25);
        log.info("put returns {} then {}", ages.put("ann", 32), ages.put("cid", 40));
        log.info("ages={} get(bob)={} get(zed)={} default={}", ages, ages.get("bob"), ages.get("zed"),
                 ages.getOrDefault("zed", 0));
        log.info("putIfAbsent {} {} remove {}", ages.putIfAbsent("bob", 99), ages.putIfAbsent("dan", 20),
                 ages.remove("cid"));
        log.info("keys={} values={} containsKey={} containsValue={}", ages.keySet(), ages.values(),
                 ages.containsKey("dan"), ages.containsValue(25));
        for (Map.Entry<String, Int> e : ages.entrySet()) {
            log.info("  {} -> {}", e.getKey(), e.getValue());
        }
        Map<String, List<Int>> scores = Map.of("ann", List.of(1, 2), "bob", List.of(3));
        log.info("scores={} equals={} hash={}", scores, scores.equals(Map.of("bob", List.of(3), "ann", List.of(1, 2))),
                 Map.of("a", 1).hashCode());
        Map<Tag, Int> byTag = new Map<>();
        byTag.put(new Tag("k"), 1);
        byTag.put(new Tag("k"), 2);
        log.info("byTag={}", byTag);

        // Varargs and overloads
        log.info("sum: {} {} {} {}", sum(), sum(4), sum(1, 2), sum(1, 2, 3));
        log.info("sum(list): {}", sum(List.of(10, 20)));
        log.info("join: {}", join("-", "a", "b", "c"));
        log.info("join none: '{}'", join("-"));

        // Objects holding collections
        TreeNode root = new TreeNode("root");
        TreeNode a = new TreeNode("a");
        a.children.add(new TreeNode("a1"));
        root.children.add(a);
        root.children.add(new TreeNode("b"));
        log.info("tree nodes: {}", root.count());

        // String hashCode matches Java
        log.info("hashes: {} {}", List.of("a", "b").hashCode(), Set.of("a", "b").hashCode());
    }
}
