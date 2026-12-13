module shop.data;

import coil.data.JpaRepository;
import coil.data.Modifying;
import coil.data.Page;
import coil.data.Pageable;
import coil.data.Param;
import coil.data.Query;
import coil.data.Sort;
import coil.util.Date;
import coil.util.DateTime;
import coil.util.List;
import coil.util.Optional;
import coil.util.Set;

public interface CustomerRepository extends JpaRepository<Customer, Int> {
    List<Customer> findAll(); // declared again, as in Spring

    Optional<Customer> findByEmail(String email);
    Customer findByNameIgnoreCase(String name);
    List<Customer> findByAgeGreaterThanEqualOrderByNameDesc(Int age);
    List<Customer> findByAgeBetweenAndActiveTrue(Int from, Int to);
    List<Customer> findByNameContaining(String part);
    List<Customer> findByNameStartingWithOrEmailEndsWithOrderById(String start, String end);
    List<Customer> findByNameLikeOrderById(String pattern);
    List<Customer> findByAgeInOrderById(List<Int> ages);
    List<Customer> findByNameNotInOrderById(Set<String> names);
    List<Customer> findByBirthday(Date birthday);
    List<Customer> findByLastSeenAfter(DateTime when);
    List<Customer> findByTokenIsNotNull();
    List<Customer> findByActive(Boolean active, Sort sort);
    List<Customer> findFirst2ByOrderByAgeDesc();
    Customer findTopByOrderByAge();
    Customer findByAge(Int age);
    Page<Customer> findByActiveTrueOrderById(Pageable pageable);
    Int countByAgeLessThan(Int age);
    Boolean existsByEmail(String email);
    Int deleteByAgeGreaterThan(Int age);
    void removeByEmail(String email);

    @Query(value = "select * from customer where age > :min and full_name <> ':x' order by age", nativeQuery = true)
    List<Customer> olderThan(@Param("min") Int age);

    @Query(value = "select avg(age) from customer", nativeQuery = true)
    Double averageAge();

    @Query(value = "select full_name from customer where id in :ids order by id", nativeQuery = true)
    List<String> names(List<Int> ids);

    @Query(value = "select max(last_seen) from customer where email = ?1", nativeQuery = true)
    Optional<DateTime> lastSeen(String email);

    @Modifying
    @Query(value = "update customer set active = ?2 where age < ?1", nativeQuery = true)
    Int setActive(Int below, Boolean active);

    @Modifying
    @Query(value = "drop table customer", nativeQuery = true)
    void drop();

    default Customer require(Int id) {
        return findById(id).orElseThrow(() -> new IllegalArgumentException("no customer " + id));
    }
}
