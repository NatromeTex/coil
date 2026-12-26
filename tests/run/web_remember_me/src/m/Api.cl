module m;

import coil.boot.Autowired;
import coil.security.Authentication;
import coil.security.InMemoryUserDetailsManager;
import coil.security.PreAuthorize;
import coil.security.User;
import coil.web.RestController;
import coil.web.httpMethod.Get;
import coil.web.httpMethod.Post;

@RestController
public class Api {
    @Autowired
    InMemoryUserDetailsManager users;

    @Get("/me")
    public String me(Authentication auth) { return auth.getName() + " " + auth.getAuthorities(); }

    @Get("/change")
    public String change() { return "change"; }

    @Get("/again")
    public String again() { return "remembered"; }

    @Get("/method")
    @PreAuthorize("isRememberMe() and not isFullyAuthenticated()")
    public String method() { return "method"; }

    // A new password: earlier cookies no longer count.
    @Post("/password")
    public String password() {
        users.updateUser(User.withUsername("ann").password("{noop}other").roles("USER").build());
        return "changed";
    }
}
