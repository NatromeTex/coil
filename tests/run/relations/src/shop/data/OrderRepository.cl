module shop.data;

import coil.boot.Repository;
import coil.data.JpaRepository;
import coil.data.Modifying;
import coil.data.Query;
import coil.util.List;

@Repository
public interface OrderRepository extends JpaRepository<Order, Int> {
    List<Order> findByCustomerOrderById(Customer customer);

    List<Order> findByCustomerId(Int id);

    List<Order> findByCustomerInAndTitleNot(List<Customer> customers, String title);

    Int countByCustomerCountryNameStartingWith(String name);

    Boolean existsByReceiptIsNull();

    Int deleteByCustomerNameIgnoreCase(String name);

    @Modifying
    @Query(value = "drop table order_tag", nativeQuery = true)
    void drop();

    @Modifying
    @Query(value = "drop table shop_order", nativeQuery = true)
    void drop2();
}
