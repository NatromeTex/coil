entry g.Main;

import coil.util.Collection;
import coil.util.List;
import coil.util.Map;
import coil.util.Set;

class Item {
}

public class Main {
    List raw;
    Map<String> half;
    Int<String> notGeneric;
    List<> diamondType;

    static void many(Int... xs) {}

    static void main(Int count) {
        List<Int> ints = new List<>();
        List<Double> ds = ints;
        Collection<Int> c = ints;
        List<Int> back = c;
        ints.add("x");
        ints.get("0");
        String s = ints.get(0);
        Collection<Int> abs = new Collection<>();
        Item it = new Item<>();
        Set<String> ss = Set.of(1, 2);
        Map<String, Int> m = Map.of("a", 1, "b");
        List<Item> items = new List<>();
        items.sort();
        List.size();
        for (String x : ints) {}
        for (Int y : 5) {}
        many(1, "two");
        var();
    }

    static void var() {
        List<Int> xs = List.of();
        Int n = List.of();
        Boolean same = new List<Int>() == new Set<Int>();
    }
}
