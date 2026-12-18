module t;

import coil.security.Authentication;
import coil.web.RestController;
import coil.web.httpMethod.Get;
import coil.web.httpMethod.Post;

@RestController
public class ApiController {
    @Get("/api/me")
    public String me(Authentication auth) {
        return "me " + auth.getName();
    }

    @Post("/api/notes")
    public String add() {
        return "added";
    }

    @Get("/public/info")
    public String info() {
        return "info";
    }

    @Get("/strict/data")
    public String data() {
        return "data";
    }
}
