module p;

import coil.data.JpaRepository;
import coil.data.Modifying;
import coil.data.Query;

public interface Accounts extends JpaRepository<Account, Int> {
    @Modifying
    @Query(value = "update account set balance = balance + ?2 where id = ?1", nativeQuery = true)
    Int change(Int id, Int by);
}
