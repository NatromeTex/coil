module api;

import coil.boot.Repository;
import coil.data.JpaRepository;
import coil.util.List;

@Repository
public interface BookRepository extends JpaRepository<Book, Int> {
    List<Book> findByAuthorNameOrderByTitle(String name);
}
