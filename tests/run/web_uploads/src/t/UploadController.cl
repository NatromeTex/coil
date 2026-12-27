module t;

import coil.http.Request;
import coil.io.BufferedReader;
import coil.io.Files;
import coil.io.Path;
import coil.lang.Exception;
import coil.lang.IOException;
import coil.util.List;
import coil.validation.BindingResult;
import coil.validation.Valid;
import coil.web.ExceptionHandler;
import coil.web.MultipartFile;
import coil.web.RequestParam;
import coil.web.RequestPart;
import coil.web.ResponseStatus;
import coil.web.RestController;
import coil.web.httpMethod.Get;
import coil.web.httpMethod.Post;

@RestController
public class UploadController {
    private MultipartFile kept;

    private String describe(MultipartFile f) throws IOException {
        if (f == null) return "null";
        return f.getName() + " [" + f.getOriginalFilename() + "] " + f.getContentType() + " " + f.getSize() + " "
            + f.isEmpty() + " '" + new BufferedReader(f.getInputStream()).readAllAsString() + "'";
    }

    @Post("/one")
    public String one(@RequestParam("file") MultipartFile upload) throws IOException {
        return describe(upload);
    }

    // A MultipartFile without an annotation is a required @RequestParam.
    @Post("/implicit")
    public String implicit(MultipartFile file, @RequestParam(required = false) MultipartFile other, String note,
                           @RequestParam(defaultValue = "1") Int count) throws IOException {
        return describe(file) + " | " + describe(other) + " | " + note + " " + count;
    }

    @Post("/many")
    public String many(@RequestPart("file") List<MultipartFile> files) throws IOException {
        String out = "";
        for (MultipartFile f : files) out += describe(f) + "; ";
        return out;
    }

    @Post("/maybe")
    public String maybe(@RequestParam(required = false) List<MultipartFile> file,
                        @RequestPart(required = false) Meta meta) {
        return (file == null) + " " + meta;
    }

    @Post("/meta")
    public String meta(@Valid @RequestPart("meta") Meta meta, @RequestPart String plain,
                       @RequestPart("file") MultipartFile file) throws IOException {
        return meta.title() + " " + meta.year() + " | " + plain + " | " + describe(file);
    }

    @Post("/checked")
    public String checked(@Valid @RequestPart("meta") Meta meta, BindingResult errors) {
        return errors.hasErrors() ? errors.getFieldError().getObjectName() + " " + errors.getFieldError().getField() : "fine";
    }

    @Post("/save")
    public String save(@RequestParam MultipartFile file) throws Exception {
        Path directory = Files.createDirectories(Path.of("build", "web_uploads_test"));
        Path target = directory.resolve("saved.txt");
        Files.writeString(target, "an older file that is replaced");
        file.transferTo(target);
        String out = Files.readString(target);
        try {
            file.transferTo(directory.resolve("again.txt"));
            out += ", copied again";
        } catch (IllegalStateException e) {
            out += ", " + e.getMessage();
        } catch (IOException e) {
            out += ", gone";
        }
        Files.delete(target);
        try {
            file.transferTo(Path.of("build", "no such directory", "x"));
        } catch (Exception e) {
            out += ", refused";
        }
        return out + ", " + file.getSize();
    }

    @Post("/nowhere")
    public String nowhere(@RequestParam MultipartFile file) throws IOException {
        file.transferTo(Path.of("build", "no such directory", "x"));
        return "saved";
    }

    @Post("/keep")
    public String keep(@RequestParam MultipartFile file) {
        kept = file;
        return "kept";
    }

    @Get("/kept")
    public String later() {
        try {
            kept.getInputStream();
            return "readable";
        } catch (IOException e) {
            return kept.getOriginalFilename() + " " + kept.getSize() + ": " + e.getMessage();
        }
    }

    @Post("/request")
    public String request(Request request) {
        return request.getParameter("a") + " " + request.getParameterValues("b") + " " + request.getParameterNames()
            + " '" + request.getBody() + "' " + request.getContentLength();
    }

    @Post("/own")
    public String own(@RequestParam MultipartFile missing) {
        return "there";
    }

    @ExceptionHandler(MissingServletRequestPartException.class)
    @ResponseStatus(400)
    public String missing(MissingServletRequestPartException e) {
        return "the controller's: " + e.getMessage();
    }
}
