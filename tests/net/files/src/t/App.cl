// The server of tests/net/files.py, which makes the files and runs it in
// their directory.
entry t.App;

import coil.Logger;
import coil.boot.Application;
import coil.boot.CoilApplication;
import coil.io.FileSystemResource;
import coil.lang.IOException;
import coil.web.RestController;
import coil.web.StreamingResponseBody;
import coil.web.httpMethod.Get;

@Application
public class App {
    public static void main() {
        CoilApplication.run(App.class);
    }
}

@Logger
@RestController
class Files {
    @Get("/big")
    public FileSystemResource big() { return new FileSystemResource("big.bin"); }

    @Get("/huge")
    public FileSystemResource huge() { return new FileSystemResource("huge.bin"); }

    @Get("/shrink")
    public FileSystemResource shrink() { return new FileSystemResource("shrink.bin"); }

    @Get("/ping")
    public String ping() { return "pong"; }

    @Get("/endless")
    public StreamingResponseBody endless() {
        return out -> {
            String block = "x".repeat(1000);
            try {
                while (true) out.write(block);
            } catch (IOException e) {
                log.info("stream ended: {}", e.getMessage());
                throw e;
            }
        };
    }
}
