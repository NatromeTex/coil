module api;

import coil.boot.Repository;
import coil.data.JpaRepository;

@Repository
public interface AuthorRepository extends JpaRepository<Author, Int> {}
