module c;

import coil.boot.Repository;
import coil.data.JpaRepository;
import coil.data.Sort;
import coil.util.List;

@Repository
public interface ShopRepository extends JpaRepository<Shop, Int> {
    List<Shop> findByAddressCity(String city);
    List<Shop> findByAddress_CityOrBillingAtLatGreaterThan(String city, Double lat);
    List<Shop> findByTagsIsNull();
    List<Shop> findByAddressCityIsNotNull(Sort sort);
    List<Shop> findByExtraIsNotNullOrderByAddressCityDesc();
}
