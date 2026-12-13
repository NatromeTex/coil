module shop.data;

import coil.boot.Repository;
import coil.data.JpaRepository;
import coil.data.Modifying;
import coil.data.Query;

@Repository
public interface TagRepository extends JpaRepository<Tag, Int> {
    Tag findByLabel(String label);

    @Modifying
    @Query(value = "drop table tag", nativeQuery = true)
    void drop();
}
