module t;

import coil.io.FileSystemResource;
import coil.io.Resource;
import coil.security.SecurityContextHolder;
import coil.web.RestController;
import coil.web.StreamingResponseBody;
import coil.web.httpMethod.Get;

@RestController
public class FileController {
    @Get("/private")
    public Resource file() { return new FileSystemResource("tests/run/web_files_security/application.toml"); }

    // The body runs after the filter chain, with the same user.
    @Get("/who")
    public StreamingResponseBody who() {
        return out -> out.write(SecurityContextHolder.getContext().getAuthentication().getName());
    }

    @Get("/open")
    public StreamingResponseBody open() {
        return out -> out.write("open to all");
    }
}
