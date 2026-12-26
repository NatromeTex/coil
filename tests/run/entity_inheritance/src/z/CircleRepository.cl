module z;

import coil.boot.Repository;
import coil.data.JpaRepository;
import coil.util.UUID;

@Repository
public interface CircleRepository extends JpaRepository<Circle, UUID> {
}
