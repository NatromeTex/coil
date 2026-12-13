entry t.Main;

import coil.Logger;
import coil.boot.Application;
import coil.boot.CoilApplication;
import coil.boot.PostConstruct;
import coil.http.HttpStatus;
import coil.http.ResponseEntity;
import coil.lang.IOException;
import coil.web.PathVariable;
import coil.web.RestController;
import coil.web.httpMethod.Get;

class NotFound extends RuntimeException {
    public NotFound(Int id) { super("no item " + id); }
}

@RestController
class Items {
    @PostConstruct
    void init() {
        try {
            Int.parseInt("none");
        } catch (NumberFormatException e) {
            ready = true;
        }
    }
    private Boolean ready = false;

    String find(Int id) throws IOException {
        if (id == 1) return "one";
        if (id == 2) throw new IOException("disk");
        if (id == 3) throw 3;
        throw new NotFound(id);
    }

    @Get("/items/{id}")
    public ResponseEntity<String> get(@PathVariable Int id) throws IOException {
        try {
            return ResponseEntity.ok(find(id));
        } catch (NotFound e) {
            return new ResponseEntity<>(e.getMessage(), HttpStatus.NOT_FOUND);
        }
    }

    @Get("/raw/{id}")
    public String raw(@PathVariable Int id) throws IOException { return find(id) + ready; }
}

@Application
public class Main {
    static void main() { CoilApplication.run(Main.class); }
}
