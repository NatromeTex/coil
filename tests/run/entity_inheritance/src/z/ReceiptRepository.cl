module z;

import coil.boot.Repository;
import coil.data.JpaRepository;
import coil.util.List;

@Repository
public interface ReceiptRepository extends JpaRepository<Receipt, Int> {
    List<Receipt> findByPaymentAmount(Double amount);
}
