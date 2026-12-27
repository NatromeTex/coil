module t;

import coil.http.Request;
import coil.io.BufferedReader;
import coil.io.Path;
import coil.lang.IOException;
import coil.util.List;
import coil.util.Map;
import coil.util.UUID;
import coil.web.MultipartFile;
import coil.web.RequestBody;
import coil.web.RequestParam;
import coil.web.RestController;
import coil.web.httpMethod.Get;
import coil.web.httpMethod.Post;

@RestController
public class UploadController {
    @Get("/ping")
    public String ping() { return "pong"; }

    // Saved under a name of the server's own.
    @Post("/upload")
    public String upload(@RequestParam("file") MultipartFile file,
                         @RequestParam(required = false) String note) throws IOException {
        String name = UUID.randomUUID().toString();
        file.transferTo(Path.of("saved", name));
        return file.getOriginalFilename() + "|" + file.getSize() + "|" + name + "|" + note;
    }

    @Post("/private/upload")
    public String privately(@RequestParam("file") MultipartFile file) throws IOException {
        return upload(file, "private");
    }

    @Post("/admin/upload")
    public String administration(@RequestParam("file") MultipartFile file) throws IOException {
        return upload(file, "admin");
    }

    @Post("/parts")
    public String parts(@RequestParam("f") List<MultipartFile> files, Request request) {
        String out = "";
        for (MultipartFile f : files) {
            out += f.getName() + "," + f.getOriginalFilename() + "," + f.getContentType() + "," + f.getSize()
                + "," + f.isEmpty() + ";";
        }
        for (String name : request.getParameterNames()) out += name + "=" + request.getParameter(name) + ";";
        return out;
    }

    @Post("/read")
    public String read(@RequestParam MultipartFile file) throws IOException {
        return new BufferedReader(file.getInputStream()).readAllAsString();
    }

    @Post("/json")
    public String json(@RequestBody Map<String, String> body) {
        return "" + body.size();
    }

    @Post("/text")
    public String text(@RequestBody String body) {
        return "" + body.length();
    }
}
