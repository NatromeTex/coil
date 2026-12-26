module c;

import coil.boot.Repository;
import coil.data.JpaRepository;
import coil.util.List;

@Repository
public interface VisitRepository extends JpaRepository<Visit, Int> {
    List<Visit> findByShopAddressCity(String city);
    List<Visit> findByShop_Address_At_LonLessThan(Double lon);
}
