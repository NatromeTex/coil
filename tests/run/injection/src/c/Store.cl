module c;

import coil.boot.Repository;
import coil.util.List;

@Repository
public class Store {
    private List<String> items = new List<>();

    public void save(String item) {
        items.add(item);
    }

    public Int count() {
        return items.size();
    }
}
