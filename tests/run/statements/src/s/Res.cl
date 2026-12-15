module s;

import coil.util.List;

import coil.Logger;

@Logger
public class Res implements AutoCloseable {
    String name;
    List<String> events;
    Boolean failClose;

    public Res(String name, List<String> events, Boolean failClose) {
        this.name = name;
        this.events = events;
        this.failClose = failClose;
    }

    public void use() { log.info("{}", "use " + name); }

    @Override
    public void close() throws Exception {
        log.info("{}", "close " + name);
        if (failClose) throw new IllegalStateException("close failed: " + name);
    }
}
