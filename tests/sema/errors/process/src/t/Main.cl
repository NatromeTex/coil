entry t.Main;

import coil.lang.Process;
import coil.lang.ProcessBuilder;
import coil.util.concurrent.Permit;
import coil.util.concurrent.Semaphore;
import coil.web.httpMethod.Get;
import coil.web.RestController;

@RestController
class Jobs {
    private final Semaphore slots = new Semaphore(1);

    @Get("/process")
    Process running() { return new ProcessBuilder("true").start(); }

    @Get("/slots")
    Semaphore free() { return slots; }

    void use() {
        slots.acquire();
        Process p = new Process();
        Permit permit = new Permit();
        ProcessBuilder b = new ProcessBuilder(1, 2);
        b.environment().put("A", "b");
        b.redirectError("discard");
    }
}

public class Main {
    static void main() {}
}
