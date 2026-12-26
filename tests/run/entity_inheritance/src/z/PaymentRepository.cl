module z;

import coil.boot.Repository;
import coil.data.JpaRepository;
import coil.util.List;

@Repository
public interface PaymentRepository extends JpaRepository<Payment, Int> {
    List<Payment> findByAmountGreaterThanOrderByAmountDesc(Double amount);
}
