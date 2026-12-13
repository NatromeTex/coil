module shop.data;

import coil.boot.Repository;
import coil.data.JpaRepository;
import coil.data.Modifying;
import coil.data.Query;

@Repository
public interface CountryRepository extends JpaRepository<Country, String> {
    @Modifying
    @Query(value = "drop table country", nativeQuery = true)
    void drop();
}
