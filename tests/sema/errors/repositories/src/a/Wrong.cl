module a;

import coil.data.JpaRepository;

public interface Wrong extends JpaRepository<Person, String> {
}
