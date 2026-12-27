module t;

import coil.Logger;
import coil.http.ResponseEntity;
import coil.io.FileSystemResource;
import coil.io.OutputStream;
import coil.io.Resource;
import coil.lang.FileNotFoundException;
import coil.lang.IOException;
import coil.lang.IllegalStateException;
import coil.web.ExceptionHandler;
import coil.web.RestController;
import coil.web.StreamingResponseBody;
import coil.web.httpMethod.Get;

class Lines implements StreamingResponseBody {
    private Int count;
    public Lines(Int count) { this.count = count; }
    public void writeTo(OutputStream out) throws IOException {
        for (Int i = 0; i < count; i++) out.write("line " + i + "\n");
    }
}

@Logger
@RestController
public class StreamController {
    private OutputStream kept;

    @ExceptionHandler(FileNotFoundException.class)
    public ResponseEntity<String> missing(FileNotFoundException e) {
        return new ResponseEntity<>("handled: " + e.getMessage().startsWith("web_files_tmp/nope"), 404);
    }

    @ExceptionHandler(IllegalStateException.class)
    public ResponseEntity<String> state(IllegalStateException e) {
        return new ResponseEntity<>("handled: " + e.getMessage(), 409);
    }

    @Get("/handled")
    public Resource handled() { return new FileSystemResource("web_files_tmp/nope"); }

    @Get("/stream")
    public StreamingResponseBody stream() {
        return out -> {
            log.info("running");
            out.write("hello ");
            out.flush();
            out.write(119);
            out.write("orld");
        };
    }

    @Get(value = "/csv", produces = "text/csv")
    public ResponseEntity<StreamingResponseBody> csv() {
        return ResponseEntity.ok(out -> out.write("a,b\n"));
    }

    @Get("/class")
    public Lines lines() { return new Lines(3); }

    @Get("/anonymous")
    public StreamingResponseBody anonymous() {
        return new StreamingResponseBody() {
            public void writeTo(OutputStream out) throws IOException {
                out.close();
                try { out.write("more"); } catch (IOException e) { log.info("{}", e); }
            }
        };
    }

    // Nothing has been sent: the usual error handling answers.
    @Get("/early")
    public ResponseEntity<StreamingResponseBody> early() {
        StreamingResponseBody body = out -> {
            out.write("never sent");
            throw new IllegalStateException("early");
        };
        return ResponseEntity.ok(body).header("Content-Disposition", "attachment");
    }

    @Get("/unhandled")
    public StreamingResponseBody unhandled() {
        return out -> {
            out.write("never sent");
            throw new IOException("unhandled");
        };
    }

    // Too late: the connection closes without the final chunk.
    @Get("/late")
    public StreamingResponseBody late() {
        return out -> {
            out.write("partial");
            out.flush();
            throw new IllegalStateException("late");
        };
    }

    @Get("/keep")
    public StreamingResponseBody keep() {
        return out -> {
            this.kept = out;
            out.write("kept");
        };
    }

    // A line break in a value doesn't start another header.
    @Get("/split")
    public ResponseEntity<String> split() {
        return ResponseEntity.ok("text").header("Content-Disposition", "attachment; filename=a\r\nX-Injected: 1\n\nb");
    }

    @Get("/after")
    public String after() {
        try {
            kept.write("x");
        } catch (IOException e) {
            return e.getMessage();
        }
        return "written";
    }
}
