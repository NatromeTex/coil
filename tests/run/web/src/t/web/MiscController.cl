module t.web;

import coil.Logger;
import coil.http.HttpStatus;
import coil.http.Request;
import coil.http.ResponseEntity;
import coil.util.List;
import coil.util.Map;
import coil.util.Set;
import coil.web.MediaType;
import coil.web.RequestBody;
import coil.web.RequestHeader;
import coil.web.RequestParam;
import coil.web.RestController;
import coil.web.RouteMapping;
import coil.web.httpMethod.Get;
import coil.web.httpMethod.Post;

@Logger
@RestController
public class MiscController {
    // No annotation: an optional request parameter.
    @Get("/hello")
    String hello(String name) {
        return "hello " + name;
    }

    @Post(value = "/echo", produces = MediaType.TEXT_PLAIN_VALUE)
    String echo(@RequestBody String body, @RequestHeader("X-Trace") String trace) {
        return trace + ": " + body;
    }

    // Every HTTP method.
    @RouteMapping("/any")
    String any(Request request) {
        return request.getMethod() + " " + request.getRequestURI() + "?" + request.getQueryString() + " x="
               + request.getParameter("x") + " agent=" + request.getHeader("user-agent");
    }

    @Get("/boom")
    String boom() {
        String s = null;
        return "" + s.length();
    }

    @Get("/map")
    Map<String, List<Int>> map() {
        return Map.of("a", List.of(1, 2), "b", new List<Int>());
    }

    @Get("/nothing")
    String nothing() {
        return null;
    }

    @Get("/tags")
    Set<String> tags(@RequestParam List<String> tag) {
        Set<String> s = new Set<>();
        for (String t : tag) {
            s.add(t);
        }
        return s;
    }

    @Get("/status")
    ResponseEntity<String> status() {
        return new ResponseEntity<>("queued", HttpStatus.ACCEPTED);
    }

    @Get("/half")
    Double half(@RequestParam Double x) {
        return x / 2;
    }

    @Get("/void")
    void ping() {
        log.info("ping");
    }
}
