module z;

import coil.boot.Repository;
import coil.data.JpaRepository;
import coil.util.List;

@Repository
public interface DogRepository extends JpaRepository<Dog, Int> {
    List<Dog> findByAgeLessThanOrderById(Int age);
    Int deleteByAge(Int age);
}
