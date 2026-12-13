module shop.data;

import coil.boot.Repository;
import coil.data.JpaRepository;
import coil.data.Modifying;
import coil.data.Query;
import coil.util.List;

@Repository
public interface CustomerRepository extends JpaRepository<Customer, Int> {
    List<Customer> findByCountry_NameOrderByName(String name);

    @Query(value = "select * from customer where name like :name", nativeQuery = true)
    List<Customer> like(String name);

    @Modifying
    @Query(value = "drop table customer", nativeQuery = true)
    void drop();
}
