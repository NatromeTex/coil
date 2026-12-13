module shop.data;

import coil.boot.Repository;
import coil.data.JpaRepository;
import coil.data.Modifying;
import coil.data.Query;
import coil.util.List;

@Repository
public interface LineRepository extends JpaRepository<Line, Int> {
    List<Line> findByOrderCustomerCountryNameOrderByOrderTitleDescIdAsc(String country);

    @Modifying
    @Query(value = "drop table line", nativeQuery = true)
    void drop();
}
