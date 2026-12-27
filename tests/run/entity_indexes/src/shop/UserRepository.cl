module shop;

import coil.data.JpaRepository;

public interface UserRepository extends JpaRepository<User, Int> {}
