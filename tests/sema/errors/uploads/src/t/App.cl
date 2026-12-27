entry t.App;

import coil.boot.Application;
import coil.util.List;
import coil.util.Set;
import coil.validation.BindingResult;
import coil.validation.Valid;
import coil.web.MultipartFile;
import coil.web.RequestBody;
import coil.web.RequestHeader;
import coil.web.RequestParam;
import coil.web.RequestPart;
import coil.web.RestController;
import coil.web.httpMethod.Post;

@Application
public class App {
    public static void main() {}
}

@RestController
class Uploads {
    @Post("/a") void a(@RequestParam Set<MultipartFile> files) {}
    @Post("/b") void b(@RequestPart("files") MultipartFile[] files) {}
    @Post("/c") void c(@RequestParam(defaultValue = "x") MultipartFile file) {}
    @Post("/d") void d(@RequestPart App app) {}
    @Post("/e") void e(@RequestBody MultipartFile file) {}
    @Post("/f") void f(@RequestBody String text, MultipartFile file) {}
    @Post("/g") void g(@RequestHeader MultipartFile file) {}
    @Post("/h") void h(@RequestPart(defaultValue = "x") String note) {}
    @Post("/i") void i(@Valid MultipartFile file, BindingResult errors) {}
    @Post("/j") void j(@RequestParam @RequestPart MultipartFile file) {}
    @Post("/k") void k(MultipartFile file) { file.getBytes(); }
}
