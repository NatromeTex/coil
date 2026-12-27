entry t.Main;

import coil.Logger;
import coil.io.BufferedReader;
import coil.io.FileSystemResource;
import coil.io.Files;
import coil.io.InputStream;
import coil.io.OutputStream;
import coil.io.Path;
import coil.io.Resource;
import coil.lang.AutoCloseable;
import coil.lang.DirectoryNotEmptyException;
import coil.lang.Exception;
import coil.lang.FileAlreadyExistsException;
import coil.lang.FileNotFoundException;
import coil.lang.FileSystemException;
import coil.lang.IOException;
import coil.lang.NoSuchFileException;
import coil.lang.NotDirectoryException;
import coil.util.Instant;
import coil.util.List;
import coil.util.Map;

// Calls on a stream don't make a component's field change.
class Sink {
    private OutputStream out;
    public Sink(OutputStream out) { this.out = out; }
    public void line(String s) throws IOException { out.write(s + "\n"); }
}

@Logger
public class Main {
    static void paths() {
        Path p = Path.of("a//b/", "c.txt");
        log.info("{} {} {}", p, p.getParent(), p.getFileName());
        log.info("{} {}", Path.of("a").getParent(), Path.of("/").getFileName());
        log.info("{} {}", Path.of("/x").getParent(), Path.of("/x").resolve("y"));
        log.info("{}", p.resolve(Path.of("/root/z")));
        log.info("{}", Path.of("").resolve("k"));
        log.info("{}", Path.of("a/./b/../c/../..").normalize().toString().isEmpty());
        log.info("{} {}", Path.of("../a/../../b").normalize(), Path.of("/../a").normalize());
        log.info("{} {} {}", p.startsWith(Path.of("a/b")), Path.of("a/bc").startsWith(Path.of("a/b")),
            Path.of("/a").startsWith(Path.of("a")));
        log.info("{} {}", p.equals(Path.of("a/b/c.txt")), p.compareTo(Path.of("a/b/d")));
        log.info("{} {}", p.toAbsolutePath().getFileName(), p.toAbsolutePath().equals(p));
        List<Path> sorted = new List<>();
        sorted.add(Path.of("b"));
        sorted.add(Path.of("a/c"));
        sorted.add(Path.of("a"));
        sorted.sort(null);
        Map<Path, Int> numbers = new Map<>();
        numbers.put(Path.of("a"), 1);
        log.info("{} {} {}", sorted, numbers.get(Path.of("a")), sorted.contains(Path.of("b")));
    }

    static void files(Path dir) throws IOException {
        Files.createDirectories(dir.resolve("sub/deep"));
        Files.createDirectories(dir.resolve("sub/deep"));
        Path a = dir.resolve("a.txt");
        log.info("{}", Files.writeString(a, "one\r\ntwo\rthree\n\nfour"));
        log.info("{} {}", Files.readAllLines(a), Files.size(a));
        log.info("{} {} {}", Files.exists(a), Files.isDirectory(a), Files.isRegularFile(a));
        log.info("{} {}", Files.isDirectory(dir), Files.isRegularFile(dir));
        log.info("{}", Files.getLastModifiedTime(a).isAfter(Instant.parse("2020-01-01T00:00:00Z")));
        Files.writeString(a, "short");
        log.info("{}", Files.readString(a));

        Path copy = dir.resolve("sub/copy.txt");
        Files.copy(a, copy);
        Path moved = dir.resolve("sub/moved.txt");
        Files.writeString(moved, "to be replaced");
        Files.move(copy, moved);
        log.info("{} {}", Files.exists(copy), Files.readString(moved));
        log.info("{}", Files.copy(Files.newInputStream(a), dir.resolve("sub/streamed")));
        Files.createDirectory(dir.resolve("empty"));
        Files.move(moved, dir.resolve("empty"));
        log.info("{}", Files.readString(dir.resolve("empty")));
        log.info("{}", Files.list(dir));
        log.info("{}", Files.walk(dir));
        log.info("{}", Files.walk(a));
        log.info("{} {}", Files.deleteIfExists(dir.resolve("empty")), Files.deleteIfExists(dir.resolve("empty")));
    }

    static void failures(Path dir) throws IOException {
        Path a = dir.resolve("a.txt");
        Path gone = dir.resolve("gone");
        try { Files.readString(gone); } catch (NoSuchFileException e) { log.info("{}", e); }
        try { Files.size(gone); } catch (FileSystemException e) { log.info("{}", e); }
        try { Files.delete(gone); } catch (IOException e) { log.info("{}", e); }
        try { Files.walk(gone); } catch (Exception e) { log.info("{}", e); }
        try { Files.newOutputStream(gone.resolve("x")); } catch (NoSuchFileException e) { log.info("{}", e.getMessage()); }
        try { Files.createDirectory(dir.resolve("sub")); } catch (FileAlreadyExistsException e) { log.info("{}", e); }
        try { Files.createDirectories(a.resolve("b")); } catch (FileAlreadyExistsException e) { log.info("{}", e); }
        try { Files.copy(a, dir.resolve("sub")); } catch (FileAlreadyExistsException e) { log.info("{}", e); }
        try {
            Files.copy(Files.newInputStream(a), a);
        } catch (FileAlreadyExistsException e) {
            log.info("{}", e);
        }
        try { Files.delete(dir.resolve("sub")); } catch (DirectoryNotEmptyException e) { log.info("{}", e); }
        try { Files.move(a, dir.resolve("sub")); } catch (DirectoryNotEmptyException e) { log.info("{}", e); }
        try { Files.move(gone, a); } catch (NoSuchFileException e) { log.info("{} {}", e, Files.exists(a)); }
        try { Files.list(a); } catch (NotDirectoryException e) { log.info("{}", e); }
        try { Files.readString(dir); } catch (IOException e) { log.info("reading a directory fails"); }
    }

    static void streams(Path dir) throws IOException {
        Path f = dir.resolve("s.bin");
        try (OutputStream out = Files.newOutputStream(f)) {
            OutputStream same = out; // one stream, not a copy
            out.write(65);
            same.write(256 + 66);
            out.write("Cé\n");
            out.flush();
            new Sink(out).line("from a sink");
            log.info("{} {}", same == out, same.equals(out));
        }
        try (InputStream in = Files.newInputStream(f)) {
            InputStream same = in;
            log.info("{} {} {}", in.read(), same.read(), in.read());
            try (OutputStream out = Files.newOutputStream(dir.resolve("rest"))) {
                log.info("{}", in.transferTo(out));
            }
            log.info("{} {}", in.read(), same == in);
        }
        log.info("{}", Files.readString(dir.resolve("rest")));

        InputStream closed = Files.newInputStream(f);
        closed.close();
        closed.close();
        try { closed.read(); } catch (IOException e) { log.info("{}", e); }
        AutoCloseable any = Files.newOutputStream(dir.resolve("any"));
        try (AutoCloseable c = any) {
            log.info("closing");
        } catch (Exception e) {
            log.info("{}", e);
        }

        Files.writeString(f, "a\r\nbb\n\rlast");
        try (BufferedReader reader = new BufferedReader(Files.newInputStream(f))) {
            String line = reader.readLine();
            while (line != null) {
                log.info("[{}]", line);
                line = reader.readLine();
            }
        }
        BufferedReader reader = new BufferedReader(Files.newInputStream(f));
        log.info("{}", reader.readLine());
        log.info("{}", reader.readAllAsString());
        reader.close();
        try { reader.readLine(); } catch (IOException e) { log.info("{}", e); }

        // larger than the buffers
        String big = "0123456789".repeat(30000);
        Files.writeString(f, big);
        log.info("{} {}", Files.readString(f).equals(big), Files.copy(Files.newInputStream(f), dir.resolve("big")));
    }

    static void resources(Path dir) throws IOException {
        Resource r = new FileSystemResource(dir.resolve("a.txt"));
        log.info("{} {} {}", r.exists(), r.getFilename(), r.contentLength());
        log.info("{}", new BufferedReader(r.getInputStream()).readLine());
        FileSystemResource missing = new FileSystemResource(dir.toString() + "/nothing");
        log.info("{} {}", missing.exists(), missing.getFilename());
        try { missing.getInputStream(); } catch (FileNotFoundException e) { log.info("not found"); }
    }

    static void remove(Path dir) throws IOException {
        if (!Files.exists(dir)) return;
        List<Path> all = Files.walk(dir);
        for (Int i = all.size() - 1; i >= 0; i--) Files.delete(all.get(i));
    }

    public static void main() throws IOException {
        Path dir = Path.of("files_test_tmp");
        remove(dir);
        paths();
        files(dir);
        failures(dir);
        streams(dir);
        resources(dir);
        remove(dir);
        log.info("{}", Files.exists(dir));
    }
}
