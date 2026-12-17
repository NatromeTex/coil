module t;

import coil.boot.Service;
import coil.security.PreAuthorize;
import coil.security.RolesAllowed;
import coil.security.Secured;

@Service
public class NoteService {
    @PreAuthorize("#owner == authentication.name or hasRole('ADMIN')")
    public String notesOf(String owner) {
        return "notes of " + owner;
    }

    @Secured("ROLE_ADMIN")
    public Int count() {
        return 42;
    }

    // Ignored, with a warning: jsr250Enabled is off.
    @RolesAllowed("NOBODY")
    public String open() {
        return "open";
    }
}
