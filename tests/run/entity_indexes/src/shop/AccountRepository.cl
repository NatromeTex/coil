module shop;

import coil.data.JpaRepository;

public interface AccountRepository extends JpaRepository<Account, Int> {}
