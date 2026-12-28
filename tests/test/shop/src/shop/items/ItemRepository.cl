module shop.items;

import coil.data.JpaRepository;
import coil.util.List;

public interface ItemRepository extends JpaRepository<Item, Int> {
    List<Item> findByName(String name);
}
