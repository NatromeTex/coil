module t;

import coil.http.HttpStatus;
import coil.http.Response;
import coil.http.ResponseEntity;
import coil.util.List;
import coil.web.ExceptionHandler;
import coil.web.PathVariable;
import coil.web.RequestBody;
import coil.web.RequestParam;
import coil.web.ResponseStatus;
import coil.web.RestController;
import coil.web.httpMethod.Get;
import coil.web.httpMethod.Post;

@RestController
public class Orders {
    @Get("/order/{id}")
    public String order(@PathVariable Int id) {
        throw new Problems.OrderProblem(id, "bad order");
    }
    @Get("/late")
    public String late() { throw new Problems.LateOrder(7); }
    @Get("/argument")
    public String argument() { throw new IllegalArgumentException("not that"); }
    @Get("/divide")
    public Int divide(@RequestParam Int by) { return 10 / by; }
    @Get("/cause")
    public String cause() throws Exception {
        throw new Problems.Checked("outer", new IllegalArgumentException("inner"));
    }
    @Get("/status")
    public String status() { throw new NotFound("nothing"); }
    @Get("/status/inherited")
    public String inherited() { throw new Problems.NoSuchItem(); }
    @Get("/status/reason")
    public String reason() { throw new Problems.Duplicate(); }
    @Get("/status/cause")
    public String statusCause() { throw new Problems.Unhandled("x", new NotFound("deep")); }
    @Get("/status/{code}")
    public String code(@PathVariable Int code) { throw new ResponseStatusException(code, "as you wish"); }
    @Get("/unhandled")
    public String unhandled() { throw new Problems.Unhandled("secret", null); }
    @Get("/builtin")
    public String builtin() { throw 404; }
    @Get("/breaks")
    public String breaks() { throw new Problems.Breaks(); }
    @Get("/index")
    public Int index() { return List.of(1).get(3); }
    @Post("/read")
    public Int read(@RequestBody Int n) { return n; }

    @Post("/created")
    @ResponseStatus(HttpStatus.CREATED)
    public String created() { return "made"; }
    @Post("/accepted")
    @ResponseStatus(HttpStatus.CREATED)
    public ResponseEntity<String> accepted() { return new ResponseEntity<String>("the entity's status wins", 202); }
    @Get("/gone")
    @ResponseStatus(code = HttpStatus.GONE, reason = "it was here")
    public String gone(Response response) {
        response.setHeader("X-Kept", "yes");
        return "ignored";
    }
}
