module h;

import coil.boot.Autowired;
import coil.web.PathVariable;
import coil.web.RestController;
import coil.web.httpMethod.Get;
import coil.web.httpMethod.Post;

@RestController
public class Api {
    @Autowired
    Orders orders;

    @Get("/orders/{owner}")
    public String order(@PathVariable String owner) {
        Order o = orders.find(owner);
        return o == null ? "none" : o.getOwner();
    }

    @Get("/maybe/{owner}")
    public String maybe(@PathVariable String owner) { return orders.maybe(owner).get().getOwner(); }

    @Get("/close/{parent}/{answer}")
    public String close(@PathVariable String parent, @PathVariable String answer) {
        return orders.close(new Order("x", true, new Customer(parent)), answer);
    }

    @Get("/sweep")
    public String sweep() {
        orders.sweep();
        return "done";
    }

    @Post("/form")
    public String form() { return "posted"; }

    @Get("/admin/x")
    public String admin() { return "admin"; }

    @Get("/plain/admin")
    public String plainAdmin() { return "plain admin"; }

    @Get("/plain/denied")
    public String denied() { return "sorry"; }

    // Thrown in a handler: the entry point gets the exception itself.
    @Get("/throws")
    public String fails() { throw new LockedException("too many tries"); }
}
