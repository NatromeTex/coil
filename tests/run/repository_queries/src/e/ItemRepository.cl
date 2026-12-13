module e;

import coil.data.JpaRepository;
import coil.data.Page;
import coil.data.PageRequest;
import coil.data.Query;
import coil.data.Transactional;
import coil.util.List;
import coil.util.Set;

@Transactional
public interface ItemRepository extends JpaRepository<Item, Int> {
    Int deleteBySizeIn(List<Int> sizes);
    List<Item> findByCheckInAndOrderOrOrgandIsNull(String a, String b);
    List<Item> findByCheckInIn(Set<String> xs);
    List<Item> findByOrderIgnoreCaseInOrderByOrderDescSize(List<String> xs);
    List<Item> findItemsBySizeNot(Int size);
    Page<Item> findFirst3BySizeGreaterThan(Int n, PageRequest page);
    List<Item> findAllByCheckInNotLikeAllIgnoreCase(String s);
    @Query(value = "select i.*, size::text from item i where /* :no ? */ size in (:xs) and '?' <> ':x' -- :y\n and id > ?2", nativeQuery = true)
    List<Item> cast(List<Int> xs, Int min);
}
