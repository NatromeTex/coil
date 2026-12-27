module t;

import coil.Logger;
import coil.boot.PostConstruct;
import coil.http.ResponseEntity;
import coil.io.FileSystemResource;
import coil.io.Files;
import coil.io.InputStream;
import coil.io.Path;
import coil.io.Resource;
import coil.lang.IOException;
import coil.util.Instant;
import coil.util.List;
import coil.web.RequestParam;
import coil.web.ResponseStatus;
import coil.web.RestController;
import coil.web.httpMethod.Get;
import coil.web.httpMethod.Post;

// A Resource of the program's own.
class Named implements Resource {
    private Path path;
    public Named(Path path) { this.path = path; }
    public Boolean exists() { return Files.exists(path); }
    public Int contentLength() throws IOException { return Files.size(path); }
    public Instant lastModified() throws IOException { return Files.getLastModifiedTime(path); }
    public String getFilename() { return "named.vtt"; }
    public InputStream getInputStream() throws IOException { return Files.newInputStream(path); }
}

@Logger
@RestController
public class FileController {
    private Path dir = Path.of("web_files_tmp");

    @PostConstruct
    void write() throws IOException {
        Files.createDirectories(dir);
        Files.writeString(dir.resolve("digits.txt"), "0123456789");
        Files.writeString(dir.resolve("empty.txt"), "");
        for (String name : List.of("a.MP4", "a.ts", "a.m3u8", "a.svg", "a.unknown", "plain")) {
            Files.writeString(dir.resolve(name), "x");
        }
    }

    @Get("/res")
    public Resource res() { return new FileSystemResource(dir.resolve("digits.txt")); }

    @Post("/res")
    public Resource posted() { return new FileSystemResource(dir.resolve("digits.txt")); }

    @Get("/file")
    public FileSystemResource file(@RequestParam("name") String name) {
        return new FileSystemResource(dir.resolve(name));
    }

    @Get("/entity")
    public ResponseEntity<Resource> entity() {
        Resource digits = new FileSystemResource(dir.resolve("digits.txt"));
        return ResponseEntity.ok(digits).header("Content-Type", "text/x-digits")
            .header("Content-Disposition", "attachment").eTag("v1")
            .lastModified(Instant.parse("2026-01-02T03:04:05Z"));
    }

    @Get(value = "/produces", produces = "application/x-produced")
    public ResponseEntity<FileSystemResource> produces() {
        return ResponseEntity.ok(new FileSystemResource("web_files_tmp/digits.txt")).header("Content-Type", "text/x-not");
    }

    @Get("/gone")
    public ResponseEntity<Resource> gone() {
        return new ResponseEntity<>(new FileSystemResource(dir.resolve("digits.txt")), 410);
    }

    @Get("/created")
    @ResponseStatus(201)
    public Resource created() { return new FileSystemResource(dir.resolve("digits.txt")); }

    @Get("/object")
    public Object object() { return new FileSystemResource(dir.resolve("digits.txt")); }

    @Get("/named")
    public Named named() { return new Named(dir.resolve("digits.txt")); }

    @Get("/nothing")
    public Resource nothing() { return null; }

    @Get("/cleanup")
    public void cleanup() throws IOException {
        List<Path> all = Files.walk(dir);
        for (Int i = all.size() - 1; i >= 0; i--) Files.delete(all.get(i));
        log.info("removed {}", !Files.exists(dir));
    }
}
