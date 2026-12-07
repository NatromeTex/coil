module t;

import coil.util.List;
import coil.util.Map;
import coil.util.Set;
import coil.web.RequestBody;
import coil.web.RequestParam;
import coil.web.RestController;
import coil.web.httpMethod.Post;

@RestController
public class JsonController {
    @Post("/person")
    Person person(@RequestBody Person p) {
        return p;
    }

    @Post("/age")
    String age(@RequestBody Person p) {
        return p.getName() + " is " + p.getAge();
    }

    @Post("/ints")
    Int sum(@RequestBody List<Int> xs) {
        Int total = 0;
        for (Int x : xs) {
            total = total + x;
        }
        return total;
    }

    @Post("/set")
    Int distinct(@RequestBody Set<String> s) {
        return s.size();
    }

    @Post("/map")
    Map<String, Double> map(@RequestBody Map<String, Double> m) {
        return m;
    }

    @Post("/people")
    Int people(@RequestBody List<Person> ps) {
        return ps.size();
    }

    @Post("/int")
    Int one(@RequestBody Int n) {
        return n * 2;
    }

    @Post("/opt")
    String opt(@RequestBody(required = false) Person p) {
        if (p == null) {
            return "no body";
        }
        return "got " + p.getName();
    }

    @Post("/nodefault")
    Int nodefault(@RequestBody NoDefault n) {
        return n.x;
    }
}
