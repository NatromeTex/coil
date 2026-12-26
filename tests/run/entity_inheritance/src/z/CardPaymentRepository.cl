module z;

import coil.boot.Repository;
import coil.data.JpaRepository;
import coil.util.List;

@Repository
public interface CardPaymentRepository extends JpaRepository<CardPayment, Int> {
    List<CardPayment> findByNumber(String number);
    List<CardPayment> findByOwnerName(String name);
}
