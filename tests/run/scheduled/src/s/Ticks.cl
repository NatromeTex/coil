module s;

import coil.Logger;
import coil.boot.Component;
import coil.util.Map;

@Logger
@Component
public class Ticks {
    private Map<String, Int> counts = new Map<>();

    public void add(String name) {
        counts.put(name, counts.getOrDefault(name, 0) + 1);
    }

    public Int of(String name) {
        return counts.getOrDefault(name, 0);
    }
}
