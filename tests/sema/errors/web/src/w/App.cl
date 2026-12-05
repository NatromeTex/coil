entry w.App;

import coil.boot.Application;
import coil.util.Map;
import coil.web.PathVariable;
import coil.web.RequestBody;
import coil.web.RequestParam;
import coil.web.RestController;
import coil.web.RouteMapping;
import coil.web.httpMethod.Get;
import coil.web.httpMethod.Post;

@Application
public class App {
    static String NOT_FINAL = "/n";

    static void main() {}
}

@RestController
@RouteMapping("/a")
class Ctrl {
    @Get("/x") void x() {}
    @Get("/x") void x2() {}
    @Post("/x") void x3() {}
    @Get("/u/{id}") void u(@PathVariable Int id) {}
    @Get("/u/{name}") void u2(@PathVariable String name) {}
    @Get("/p/{id}") void p(@PathVariable Int userId) {}
    @Get("/bad/*") void wild() {}
    @Get("/v/{a}/{a}") void twiceVar(@PathVariable String a) {}
    @Get("/obj") void obj(User u) {}
    @Get("/body") void body(@RequestBody Int n) {}
    @Get("/map") void map(@RequestParam Map<String, Int> m) {}
    @Get("/req") void req(@RequestParam(required = 1) String s) {}
    @Get(path = "/z", value = "/y") void z() {}
    @Get(foo = "/z") void foo() {}
    @Get("/s") static void stat() {}
    @Get("/two") @Post("/two") void two() {}
    @Get("/pv") void twoAnns(@PathVariable @RequestParam String s) {}
    void plainMethod(@RequestParam String s) {}
    @Get(value = 42) void notString() {}
    @Get(App.NOT_FINAL) void nonConstant() {}
}

class User {}

class NotController {
    @Get("/n") void n() {}
}

@RouteMapping("/p")
class PrefixOnly {}

@RestController
@Get("/c")
class GetOnClass {}
