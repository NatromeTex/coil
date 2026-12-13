module shop.data;

import coil.boot.Repository;
import coil.data.JpaRepository;
import coil.data.Modifying;
import coil.data.Query;
import coil.util.UUID;

@Repository
public interface ReceiptRepository extends JpaRepository<Receipt, UUID> {
    @Modifying
    @Query(value = "drop table receipt", nativeQuery = true)
    void drop();
}
