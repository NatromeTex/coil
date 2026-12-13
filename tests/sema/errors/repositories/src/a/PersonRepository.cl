module a;

import coil.data.JpaRepository;
import coil.data.Modifying;
import coil.data.Page;
import coil.data.Pageable;
import coil.data.Param;
import coil.data.Query;
import coil.data.Sort;
import coil.util.List;
import coil.util.Optional;
import coil.util.Set;

public interface PersonRepository extends JpaRepository<Person, Int> {
    // names
    List<Person> people();
    List<Person> findByNme(String name);
    List<Person> findByNote(String note);
    List<Person> findByNameOrderByHeight(String name);
    List<Person> findByNameAnd(String name);
    List<Person> findTop0ByName(String name);
    Int countFirst3ByName(String name);
    List<Person> findByAgeContaining(String age);
    List<Person> findByNameTrue();
    List<Person> findByAgeIgnoreCase(Int age);

    // parameters
    List<Person> findByAge(String age);
    List<Person> findByAgeBetween(Int from);
    List<Person> findByName(String name, Int age);
    List<Person> findByNameIn(String name);
    Int countByName(String name, Sort sort);

    // results
    Set<Person> findByActive(Boolean active);
    Page<Person> findByActiveTrue();
    Boolean countByActive(Boolean active);
    Int existsByName(String name);
    List<Person> deleteByName(String name);

    // the library's methods
    List<Person> findAll(Sort sort);
    Set<Person> findAll();
    default Int count() { return 0; }

    // @Query
    @Query("select p from Person p")
    List<Person> jpql();
    @Query(value = "select * from person where name = :nme", nativeQuery = true)
    Person wrongName(String name);
    @Query(value = "select * from person where name = ?2", nativeQuery = true)
    Person wrongNumber(String name);
    @Query(value = "select * from person where name = ?", nativeQuery = true)
    Person noNumber(String name);
    @Query(value = "select * from person", nativeQuery = true)
    Person unused(@Param("n") String name);
    @Query(value = "select * from person", nativeQuery = true)
    List<Person> sorted(Sort sort);
    @Query(value = "delete from person", nativeQuery = true)
    void notModifying();
    @Modifying
    @Query(value = "delete from person", nativeQuery = true)
    Boolean badModifying();
    @Query(value = "select name, age from person", nativeQuery = true)
    List<List<String>> badResult();
    @Modifying
    Int deleteByAge(Int age);
}
