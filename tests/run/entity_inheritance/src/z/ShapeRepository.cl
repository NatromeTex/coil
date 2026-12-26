module z;

import coil.boot.Repository;
import coil.data.JpaRepository;
import coil.util.List;
import coil.util.UUID;

@Repository
public interface ShapeRepository extends JpaRepository<Shape, UUID> {
    List<Shape> findByLabelOrderByLabel(String label);
}
