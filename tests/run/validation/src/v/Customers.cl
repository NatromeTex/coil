module v;

import coil.data.JpaRepository;

public interface Customers extends JpaRepository<Customer, Int> {}
