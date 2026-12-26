module z;

import coil.boot.Repository;
import coil.data.JpaRepository;

@Repository
public interface LineRepository extends JpaRepository<Line, Int> {}
