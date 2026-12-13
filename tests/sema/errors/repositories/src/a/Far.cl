module a;

import b.Elsewhere;
import coil.data.CrudRepository;

public interface Far extends CrudRepository<Elsewhere, Int> {
}
