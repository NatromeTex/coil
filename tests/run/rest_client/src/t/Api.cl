module t;

import coil.http.ResponseEntity;
import coil.util.List;
import coil.util.Map;
import coil.web.httpMethod.Delete;
import coil.web.httpMethod.Get;
import coil.web.PathVariable;
import coil.web.httpMethod.Post;
import coil.web.httpMethod.Put;
import coil.http.Request;
import coil.web.RequestBody;
import coil.web.RouteMapping;
import coil.web.RequestParam;
import coil.web.RestController;

@RestController
@RouteMapping("/api")
public class Api {
    @Get("/books")
    public List<Book> books() {
        return List.of(new Book("Dune", 1965), new Book("Emma", 1815));
    }

    @Post("/books")
    public ResponseEntity<Book> add(@RequestBody Book book, Request request) {
        ResponseEntity<Book> made = new ResponseEntity<>(book, 201);
        return made.header("X-Sent-Type", request.getContentType());
    }

    @Get("/echo/{a}/{b}")
    public String echo(@PathVariable String a, @PathVariable String b, @RequestParam String q) {
        return a + "|" + b + "|" + q;
    }

    @Post("/form")
    public String form(Request request) {
        return request.getContentType() + " " + request.getParameter("name") + " " + request.getParameter("note");
    }

    @Put("/text")
    public String text(@RequestBody String body, Request request) {
        return request.getContentType() + " " + body + " " + request.getHeader("X-Tag") + " "
            + request.getHeader("Accept");
    }

    @Delete("/books/{id}")
    public ResponseEntity<String> remove(@PathVariable Int id) {
        return new ResponseEntity<>(204);
    }

    @Get("/status/{code}")
    public ResponseEntity<String> status(@PathVariable Int code) {
        ResponseEntity<String> answer = new ResponseEntity<>("status " + code, code);
        return answer.header("X-Why", "asked");
    }
}
