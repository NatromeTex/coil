entry t.Main;

import coil.Logger;
import coil.io.Files;
import coil.io.OutputStream;
import coil.io.Path;
import coil.lang.Exception;
import coil.lang.IllegalArgumentException;
import coil.lang.IllegalThreadStateException;
import coil.lang.IOException;
import coil.lang.InterruptedException;
import coil.lang.Process;
import coil.lang.ProcessBuilder;
import coil.util.Duration;
import coil.util.List;

// Starting a process doesn't change the component that holds it.
class Runner {
    private final ProcessBuilder echo = new ProcessBuilder("sh", "-c", "echo held");
    public String run() throws IOException {
        return echo.start().inputReader().readAllAsString().trim();
    }
}

@Logger
public class Main {
    static ProcessBuilder sh(String script) {
        return new ProcessBuilder("sh", "-c", script);
    }

    static String output(ProcessBuilder builder) throws IOException, InterruptedException {
        try (Process p = builder.start()) {
            String text = p.inputReader().readAllAsString().replace("\n", "|");
            p.waitFor();
            return text;
        }
    }

    static void streams() throws IOException, InterruptedException {
        try (Process p = sh("echo one; echo two; echo wrong >&2; exit 3").start()) {
            log.info("{} {}", p.inputReader().readLine(), p.inputReader().readLine());
            log.info("{}", p.inputReader().readLine() == null);
            log.info("{}", p.errorReader().readAllAsString().trim());
            log.info("{} {} {}", p.waitFor(), p.exitValue(), p.isAlive());
            log.info("{} {}", p.pid() > 0, p.toString().endsWith("exitValue=3]"));
            log.info("{}", p.waitFor(Duration.ZERO));
        }
        log.info("{}", output(sh("echo a; echo b >&2; echo c").redirectErrorStream(true)));
        // Far more than a pipe holds, which nobody reads.
        ProcessBuilder noisy = sh("head -c 1000000 /dev/zero >&2; echo done");
        noisy.redirectError(ProcessBuilder.Redirect.DISCARD);
        log.info("{}", output(noisy));
        log.info("{}|", output(sh("echo unseen").redirectOutput(ProcessBuilder.Redirect.DISCARD)));
        ProcessBuilder shown = sh("echo inherited");
        shown.redirectOutput(ProcessBuilder.Redirect.INHERIT);
        try (Process p = shown.start()) {
            p.waitFor();
            log.info("{}|", p.inputReader().readAllAsString());
        }
    }

    static void input() throws IOException, InterruptedException {
        try (Process p = new ProcessBuilder("cat").start()) {
            OutputStream to = p.getOutputStream();
            to.write("first\n");
            to.flush();
            log.info("{}", p.inputReader().readLine());
            to.write("second\n");
            to.close();
            log.info("{} {}", p.inputReader().readAllAsString().trim(), p.waitFor());
        }
    }

    static void files(Path dir) throws IOException, InterruptedException {
        Files.createDirectories(dir);
        Files.writeString(dir.resolve("marker.txt"), "found it");
        log.info("{}", output(new ProcessBuilder("cat", "marker.txt").directory(dir)));
        Path copy = dir.resolve("big.bin");
        try (Process p = sh("head -c 3000000 /dev/zero").start();
             OutputStream to = Files.newOutputStream(copy)) {
            log.info("{}", p.getInputStream().transferTo(to));
        }
        log.info("{}", Files.size(copy));
    }

    static void environment() throws IOException, InterruptedException {
        ProcessBuilder show = sh("echo \"[$COIL_NEW][${COIL_GIVEN-unset}]\"");
        log.info("{}", output(show));
        show.putEnvironment("COIL_NEW", "two words");
        log.info("{}", output(show));
        show.removeEnvironment("COIL_GIVEN");
        log.info("{}", output(show));
        ProcessBuilder cleared = sh("echo \"[$COIL_NEW][${COIL_GIVEN-unset}]\"");
        cleared.clearEnvironment();
        cleared.putEnvironment("COIL_NEW", "only");
        log.info("{}", output(cleared));
        try {
            show.putEnvironment("A=B", "c");
        } catch (IllegalArgumentException e) {
            log.info("{}", e.getMessage());
        }
    }

    static void values() {
        List<String> command = List.of("cat", "x");
        ProcessBuilder a = new ProcessBuilder(command);
        command.add("y");
        ProcessBuilder b = a;
        b.command("echo");
        log.info("{} {} {}", a.command(), b.command(), a.directory());
        log.info("{} {}", a.redirectErrorStream(), ProcessBuilder.Redirect.DISCARD);
    }

    static void failures(Path dir) throws InterruptedException {
        try {
            new ProcessBuilder("coil-no-such-program", "x").start();
        } catch (IOException e) {
            log.info("{} {}", e.getMessage().startsWith("Cannot run program \"coil-no-such-program\": "),
                e.getMessage().contains("error=2, "));
        }
        try {
            new ProcessBuilder("cat").directory(dir.resolve("absent")).start();
        } catch (IOException e) {
            log.info("{}", e.getMessage().startsWith("Cannot run program \"cat\" (in directory \""));
        }
        try {
            new ProcessBuilder("sh", "a\0b").start();
        } catch (IOException e) {
            log.info("{}", e.getMessage());
        }
    }

    static void ending() throws IOException, InterruptedException {
        Process p = new ProcessBuilder("sleep", "30").start();
        log.info("{} {}", p.waitFor(Duration.ofMillis(100)), p.isAlive());
        try {
            p.exitValue();
        } catch (IllegalThreadStateException e) {
            log.info("{}", e.getMessage());
        }
        p.destroy();
        log.info("{} {}", p.waitFor(Duration.ofSeconds(20)), p.exitValue() != 0);
        Process forced = new ProcessBuilder("sleep", "30").start().destroyForcibly();
        log.info("{} {}", forced.waitFor() != 0, forced.equals(p));
        Process kept;
        try (Process q = new ProcessBuilder("sleep", "30").start()) {
            kept = q;
        }
        log.info("{} {}", kept.isAlive(), kept.exitValue() != 0);
        // One that ignores being asked is killed.
        try (Process q = sh("trap '' TERM; echo ready; exec sleep 30").start()) {
            log.info("{}", q.inputReader().readLine());
            kept = q;
        }
        kept.close();
        log.info("{}", kept.isAlive());
        try {
            kept.getInputStream().read();
        } catch (IOException e) {
            log.info("{}", e.getMessage());
        }
        // Writing to one that has ended fails; it doesn't end this program.
        Process gone = new ProcessBuilder("true").start();
        gone.waitFor();
        try {
            gone.getOutputStream().write("late");
        } catch (IOException e) {
            log.info("{}", e.getMessage());
        }
    }

    static void main() throws Exception {
        Path dir = Path.of("build/process-test");
        streams();
        input();
        files(dir);
        environment();
        values();
        failures(dir);
        ending();
        Runner runner = new Runner();
        log.info("{}", runner.run());
    }
}
