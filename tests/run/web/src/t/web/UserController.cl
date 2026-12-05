module t.web;

import coil.Logger;
import coil.boot.Autowired;
import coil.http.HttpStatus;
import coil.http.ResponseEntity;
import coil.util.List;
import coil.web.PathVariable;
import coil.web.RequestParam;
import coil.web.RestController;
import coil.web.RouteMapping;
import coil.web.httpMethod.Delete;
import coil.web.httpMethod.Get;
import coil.web.httpMethod.Post;
import t.User;
import t.UserService;

@Logger
@RestController
@RouteMapping("/users")
public class UserController {
    @Autowired UserService users;

    @Get
    List<User> list() {
        return users.all();
    }

    @Get("/{id}")
    ResponseEntity<User> get(@PathVariable Int id) {
        User u = users.find(id);
        if (u == null) {
            return ResponseEntity.notFound();
        }
        return ResponseEntity.ok(u);
    }

    // A literal segment beats {id}.
    @Get("/count")
    Int count() {
        return users.count();
    }

    @Post
    ResponseEntity<User> create(@RequestParam String name, @RequestParam(defaultValue = "18") Int age) {
        User u = users.add(name, age);
        log.info("created {}", u.getName());
        return new ResponseEntity<>(u, HttpStatus.CREATED).header("Location", "/users/" + u.getId());
    }

    @Delete("/{id}")
    void delete(@PathVariable("id") Int userId) {
        log.info("deleted {}: {}", userId, users.remove(userId));
    }
}
