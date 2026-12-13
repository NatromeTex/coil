module shop.data;

import coil.data.CrudRepository;
import coil.util.List;

// Not a component: the repositories that extend it are.
public interface BaseRepository<T, ID> extends CrudRepository<T, ID> {
    List<T> findByNameOrderByName(String name);
}
