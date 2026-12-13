module library;

import coil.util.List;
import coil.web.RequestBody;
import coil.web.RestController;
import coil.web.httpMethod.Get;
import coil.web.httpMethod.Post;

@RestController
public class Api {
    @Post("/user")
    public User user(@RequestBody User user) { return user; }

    @Post("/user/all")
    public String all(@RequestBody User u) {
        return u.getName() + " " + u.getEmail() + " " + u.getPassword() + " " + u.getFailedLogins();
    }

    @Get("/item")
    public Item item() { return new Item(); }

    @Post("/item")
    public List<Object> item(@RequestBody Item item) { return List.of(item, item.reveal()); }
}
