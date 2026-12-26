module o;

import coil.security.Authentication;
import coil.security.AuthenticationPrincipal;
import coil.security.oauth2.OAuth2AuthenticationToken;
import coil.security.oauth2.OAuth2User;
import coil.security.oauth2.OidcUser;
import coil.web.RestController;
import coil.web.httpMethod.Get;

@RestController
public class Pages {
    @Get("/home")
    public String home(@AuthenticationPrincipal OAuth2User user) {
        return "home of " + user.getName();
    }

    @Get("/me")
    public String me(Authentication auth, @AuthenticationPrincipal OidcUser user) {
        String via = auth instanceof OAuth2AuthenticationToken token ? token.getAuthorizedClientRegistrationId() : "?";
        return auth.getName() + " via " + via + ": " + user.getFullName() + " " + user.getEmail() + " "
            + auth.getAuthorities() + " " + user.getIdToken().getAudience();
    }

    @Get("/admin")
    public String admin(@AuthenticationPrincipal OAuth2User user) {
        return "admin " + user.getAttribute("email");
    }

    @Get("/api/me")
    public String api(Authentication auth) {
        return "api " + auth.getName();
    }
}
