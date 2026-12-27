module t;

import coil.web.PathVariable;
import coil.web.RestController;
import coil.web.httpMethod.Delete;
import coil.web.httpMethod.Get;

// Variables inside segments, and which of two matching routes wins. The less
// specific routes are declared first here and last in ReverseController.
@RestController
public class Controller {
    @Get("/movie/{id}/{file}")
    String any(@PathVariable String id, @PathVariable String file) {
        return "any " + id + " " + file;
    }

    @Get("/movie/{id}/segment-{n}.ts")
    String segment(@PathVariable String id, @PathVariable Int n) {
        return "segment " + id + " " + n;
    }

    @Get("/movie/{id}/segment-0.ts")
    String first(@PathVariable String id) {
        return "first " + id;
    }

    @Get("/static/poster/{file}")
    String file(@PathVariable String file) {
        return "file " + file;
    }

    @Get("/static/poster/{id}.avif")
    String poster(@PathVariable String id) {
        return "poster " + id;
    }

    @Get("/dl/{name}-{version}.{ext}")
    String download(@PathVariable String name, @PathVariable String version, @PathVariable String ext) {
        return "name=" + name + " version=" + version + " ext=" + ext;
    }

    @Get("/dl/{file}")
    String plain(@PathVariable String file) {
        return "one " + file;
    }

    // No /pkg/{file} route competes with this one.
    @Get("/pkg/{name}-{version}.{ext}")
    String pkg(@PathVariable String name, @PathVariable String version, @PathVariable String ext) {
        return "name=" + name + " version=" + version + " ext=" + ext;
    }

    @Get("/tie/a{x}")
    String prefix(@PathVariable String x) {
        return "prefix " + x;
    }

    @Get("/tie/{x}z")
    String suffix(@PathVariable String x) {
        return "suffix " + x;
    }

    @Delete("/movie/{id}/segment-{n}.ts")
    String drop(@PathVariable String id, @PathVariable String n) {
        return "drop " + id + " " + n;
    }

    @Get("/x/{x}_{y}_{z}")
    String three(@PathVariable String x, @PathVariable String y, @PathVariable String z) {
        return x + "|" + y + "|" + z;
    }
}
