module shop.data;

import coil.boot.Repository;
import coil.data.Modifying;
import coil.data.Query;

@Repository("countries")
public interface CountryRepository extends BaseRepository<Country, String> {
    @Modifying
    @Query(value = "drop table country", nativeQuery = true)
    void drop();
}
