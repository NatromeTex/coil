module z;

import coil.boot.Repository;
import coil.data.JpaRepository;

@Repository
public interface KeeperRepository extends JpaRepository<Keeper, Int> {
}
