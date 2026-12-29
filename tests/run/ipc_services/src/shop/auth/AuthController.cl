module shop.auth;

import coil.web.PathVariable;
import coil.http.Request;
import coil.web.RestController;
import coil.web.httpMethod.Get;

@RestController
public class AuthController {

    @Get("/auth/check/{user}")
    public String check(@PathVariable String user, Request request) {
        return user + " allowed, caller '" + request.getRemoteAddr() + "'";
    }
}
