entry t.Main;

import coil.Logger;
import coil.boot.CoilApplication;
import coil.boot.ApplicationContext;
import coil.boot.Environment;
import coil.util.List;

@Logger
public class Main {

    static void main(Int argc, List<String> argv) {
        log.debug("debug before run is shown");
        Class<App> cls = App.class;
        log.info("{} | {} | {} | {}", cls, cls.getName(), cls.getSimpleName(), App.class == cls);
        log.info("equals={} hash={}", cls.equals(App.class), cls.hashCode() == App.class.hashCode());

        ApplicationContext ctx = CoilApplication.run(App.class, argc, argv);
        log.debug("debug after run is hidden");
        log.info("ctx {} active={} id={}", ctx, ctx.isActive(), ctx.getId());
        log.info("startup date set: {}", ctx.getStartupDate() > 0);

        Environment env = ctx.getEnvironment();
        log.info("port={} url={}", env.getProperty("server.port"), env.getProperty("server.url"));
        log.info("missing={} default={}", env.getProperty("nope"), env.getProperty("nope", "dflt"));
        log.info("contains {} {}", env.containsProperty("server.host"), env.containsProperty("nope"));
        log.info("mode={} nested={}", env.getProperty("app.mode"), env.getProperty("app.nested.key"));
        log.info("ports={} first={} third={}", env.getProperty("app.ports"), env.getProperty("app.ports[0]"),
                 env.getProperty("app.ports[2]"));
        log.info("cli={} plain={}", env.getProperty("cli.only"), env.getProperty("plain-arg"));
        log.info("lenient: {}", env.resolvePlaceholders("x=${nope} y=${server.port} z=${nope:def}"));
        log.info("strict: {}", env.resolveRequiredPlaceholders("${server.host}:${server.port}"));
        log.info("name={} version={}", env.getProperty("coil.application.name"),
                 env.getProperty("coil.application.version"));
        log.info("env {} equal={}", env, env.equals(ctx.getEnvironment()));

        ApplicationContext second = CoilApplication.run(Worker.class);
        ApplicationContext copy = second;
        log.info("copy == second: {}; ctx == second: {}", copy == second, ctx == second);
        copy.close();
        log.info("second active={}", second.isActive());
        second.close();
        log.info("exit code {}", CoilApplication.exit(second));

        Quiet.talk();
        log.info("main ends; App closes after this");
    }
}
