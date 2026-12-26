module z;

import coil.boot.Repository;
import coil.data.JpaRepository;
import coil.data.Param;
import coil.data.Query;
import coil.util.List;

@Repository
public interface AnimalRepository extends JpaRepository<Animal, Int> {
    List<Animal> findByNameContainingOrderById(String part);
    List<Animal> findByKeeperName(String name);
    @Query(value = "select id from animal where name = :name", nativeQuery = true)
    List<Animal> named(@Param("name") String name);
    @Query(value = "select * from animal order by id desc", nativeQuery = true)
    List<Animal> backwards();
}
