module e;

import coil.boot.Autowired;
import coil.boot.Service;
import coil.data.Transactional;
import coil.util.List;

@Service
public class Base {
    @Autowired
    ItemRepository items;

    @Transactional
    public <T> T echo(T x) { return x; }

    @Transactional
    public Int sum(List<Int> xs) {
        Int total = 0;
        Int factor = 2;
        xs.forEach(x -> { items.save(new Item(x * factor, null)); });
        for (Int x : xs) total = total + x;
        if (total > 100) return total;
        items.deleteBySizeIn(List.of(2, 4));
        return total;
    }
}
