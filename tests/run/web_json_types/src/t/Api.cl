module t;

import coil.http.ResponseEntity;
import coil.util.Date;
import coil.util.List;
import coil.util.Map;
import coil.util.Set;
import coil.web.RequestBody;
import coil.web.RestController;
import coil.web.httpMethod.Get;
import coil.web.httpMethod.Post;

@RestController
public class Api {
    private Dog rex() {
        Dog rex = new Dog();
        rex.setId(1);
        rex.setName("Rex");
        rex.setSecret("x");
        Cat tom = new Cat();
        tom.setName("Tom");
        rex.setFriend(tom);
        return rex;
    }

    @Get("/animals")
    public List<Animal> animals() { return List.of(rex(), new Cat()); }

    @Get("/named")
    public Named named() { return rex(); }

    @Get("/map")
    public Map<String, Object> map() {
        Map<String, Object> m = new Map<>();
        m.put("text", "a \"b\"");
        m.put("number", 1);
        m.put("half", 0.5);
        m.put("yes", true);
        m.put("none", null);
        m.put("letter", 'c');
        m.put("day", Date.of(2026, 12, 14));
        m.put("list", List.of(1, 2));
        m.put("dogs", Set.of(rex()));
        m.put("box", new Box<Int>());
        return m;
    }

    @Get("/object")
    public Object object() { return rex(); }

    @Get("/text")
    public ResponseEntity<Object> text() { return new ResponseEntity<>("plain", 200); }

    @Get("/entity")
    public ResponseEntity<Object> entity() { return new ResponseEntity<>(Map.of("error", "gone"), 410); }

    @Get("/problem")
    public ResponseEntity<Object> problem() {
        return new ResponseEntity<>(new Problem("bad", 7), 500);
    }

    @Get("/ratio")
    public Anything ratio() {
        Anything a = new Anything();
        a.ratio = 0.0 / 0.0;
        return a;
    }

    @Post("/dog")
    public Dog dog(@RequestBody Dog dog) { return dog; }

    @Post("/box")
    public DogBox box(@RequestBody DogBox box) { return box; }

    @Post("/times")
    public Times times(@RequestBody Times times) { return times; }

    @Post("/anything")
    public Anything anything(@RequestBody Anything a) { return a; }

    @Post("/raw")
    public Object raw(@RequestBody Object o) { return o; }

    @Post("/days")
    public List<Date> days(@RequestBody List<Date> days) { return days; }

    @Post("/kinds")
    public String kinds(@RequestBody Map<String, Object> m) {
        String s = "";
        for (Map.Entry<String, Object> e : m.entrySet()) {
            Object v = e.getValue();
            if (v instanceof Int) s = s + "Int ";
            if (v instanceof Double) s = s + "Double ";
            if (v instanceof String) s = s + "String ";
            if (v instanceof Boolean) s = s + "Boolean ";
        }
        return s;
    }
}
