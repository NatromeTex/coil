module t;

import coil.Logger;
import coil.boot.Value;
import coil.http.ResponseEntity;
import coil.io.OutputStream;
import coil.io.Path;
import coil.lang.IOException;
import coil.lang.InterruptedException;
import coil.lang.Process;
import coil.lang.ProcessBuilder;
import coil.util.List;
import coil.util.concurrent.Permit;
import coil.web.RequestParam;
import coil.web.RestController;
import coil.web.StreamingResponseBody;
import coil.web.httpMethod.Get;

@Logger
@RestController
public class Jobs {
    private final Gate gate;
    @Value("${env.COIL_TEST_PYTHON}")
    private String python;

    public Jobs(Gate gate) {
        this.gate = gate;
    }

    @Get("/ping")
    String ping() { return "pong"; }

    // Video as ffmpeg would send it: endless output, to a client that leaves.
    @Get("/stream")
    ResponseEntity<StreamingResponseBody> stream(@RequestParam("script") String script) {
        StreamingResponseBody body = out -> {
            ProcessBuilder command = new ProcessBuilder(python, "-u", "-c", script);
            command.redirectError(ProcessBuilder.Redirect.DISCARD);
            Process process = command.start();
            try (Permit permit = gate.streamPermit(); Process p = process) {
                log.info("streaming pid={} permit={}", p.pid(), permit != null);
                p.getInputStream().transferTo(out);
                log.info("stream ended");
            } catch (IOException e) {
                log.info("client left: pid={} alive={} free={}", process.pid(), process.isAlive(), gate.freeStreams());
            }
        };
        return ResponseEntity.ok(body);
    }

    @Get("/args")
    String args(@RequestParam("a") List<String> a, @RequestParam("env") String env)
            throws IOException, InterruptedException {
        String script = "import os,sys; print(ascii(sys.argv[1:])); print(ascii(os.environ.get('COIL_VALUE')))";
        List<String> command = new List<>();
        command.add(python);
        command.add("-c");
        command.add(script);
        for (String s : a) command.add(s);
        ProcessBuilder builder = new ProcessBuilder(command);
        builder.putEnvironment("COIL_VALUE", env);
        try (Process p = builder.start()) {
            return p.inputReader().readAllAsString();
        }
    }

    // What a child has open besides its standard streams.
    @Get("/open")
    String open(@RequestParam("script") String script) throws IOException, InterruptedException {
        ProcessBuilder builder = new ProcessBuilder(python, "-c", script);
        builder.redirectErrorStream(true);
        try (Process p = builder.start()) {
            return p.inputReader().readAllAsString();
        }
    }

    // Nothing keeps the Process: it runs on, and is reaped when it ends.
    @Get("/forget")
    String forget(@RequestParam("marker") String marker) throws IOException {
        String script = "import sys,time; time.sleep(0.2); print('x' * 1000); sys.stdout.flush(); "
            + "open(sys.argv[1], 'w').write('done')";
        new ProcessBuilder(python, "-c", script, marker).start();
        return "started";
    }

    @Get("/enter")
    String enter() throws InterruptedException { return gate.enter(); }
    @Get("/queued")
    String queued() { return "" + gate.queued(); }
    @Get("/release")
    String release() {
        gate.open();
        return "released";
    }
    @Get("/join")
    String join() throws InterruptedException { return "exit " + (gate.join() != 0); }
    @Get("/alive")
    String alive() { return "" + gate.alive(); }
    @Get("/end")
    String end() {
        gate.end();
        return "ended";
    }
}
