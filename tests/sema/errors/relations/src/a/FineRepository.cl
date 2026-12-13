module a;

import coil.boot.Repository;
import coil.data.JpaRepository;
import coil.util.List;

@Repository
public interface FineRepository extends JpaRepository<Fine, Int> {
    List<Fine> findByThirdName(String name);
    List<Fine> findByThirdName2(String name);
    List<Fine> findByThirdNope(String name);
    List<Fine> findByThirdName(Int name);
    List<Fine> findByThird(Int id);
    List<Fine> findByThirdGreaterThan(Third third);
    List<Fine> findByThirdLike(String third);
    List<Fine> findByThirds(Third third);
}
