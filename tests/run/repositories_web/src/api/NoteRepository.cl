module api;

import coil.data.JpaRepository;
import coil.data.Page;
import coil.data.Pageable;
import coil.util.Optional;

public interface NoteRepository extends JpaRepository<Note, Int> {
    Optional<Note> findFirstByTextContainingIgnoreCaseOrderById(String text);
    Page<Note> findByDone(Boolean done, Pageable page);
}
