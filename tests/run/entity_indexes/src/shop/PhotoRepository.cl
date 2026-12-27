module shop;

import coil.data.JpaRepository;

public interface PhotoRepository extends JpaRepository<Photo, Int> {}
