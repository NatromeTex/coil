module t;

import coil.boot.Autowired;
import coil.security.Authentication;
import coil.security.AuthenticationPrincipal;
import coil.security.CsrfToken;
import coil.security.SecurityContextHolder;
import coil.security.UserDetails;
import coil.web.PathVariable;
import coil.web.RequestBody;
import coil.web.RestController;
import coil.web.httpMethod.Delete;
import coil.web.httpMethod.Get;
import coil.web.httpMethod.Post;

@RestController
public class NoteController {
    @Autowired
    NoteService notes;

    @Get("/public/hello")
    public String hello(Authentication auth) {
        return "hello " + (auth == null ? "anonymous" : auth.getName());
    }

    @Get("/public/blocked")
    public String blocked() {
        return "not reached";
    }

    @Get("/me")
    public String me(Authentication auth) {
        return auth.getName() + " " + auth.getAuthorities();
    }

    @Get("/principal")
    public String principal(@AuthenticationPrincipal UserDetails user) {
        String fromHolder = SecurityContextHolder.getContext().getAuthentication().getName();
        return user.getUsername() + " " + fromHolder;
    }

    @Get("/admin/stats")
    public String stats() {
        return "count " + notes.count();
    }

    @Get("/notes/{owner}")
    public String notesOf(@PathVariable String owner) {
        return notes.notesOf(owner);
    }

    @Get("/count")
    public Int count() {
        return notes.count();
    }

    @Get("/open")
    public String open() {
        return notes.open();
    }

    @Delete("/notes/{id}")
    public String delete(@PathVariable Int id) {
        return "deleted " + id;
    }

    @Post("/api/notes")
    public String add(@RequestBody String text) {
        return "added " + text;
    }

    @Post("/form")
    public String form(CsrfToken token) {
        return "posted with " + token.getParameterName();
    }
}
