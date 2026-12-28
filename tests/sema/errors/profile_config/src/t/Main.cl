entry t.Main;

import coil.boot.Application;
import coil.boot.Autowired;
import coil.boot.Bean;
import coil.boot.CoilApplication;
import coil.boot.Component;
import coil.boot.Configuration;
import coil.boot.ConfigurationProperties;
import coil.boot.Profile;
import coil.util.List;
import coil.util.Map;

@Profile("dev")
@Application
public class Main {
    @Autowired
    private Later later;

    public static void main() { CoilApplication.run(Main.class); }
}

@Component
@Profile("dev")
@Profile("prod")
class Twice {}

@Component
@Profile
class None {}

@Component
@Profile("a & b | c")
class Mixed {}

@Component
@Profile({"ok", "(open"})
class Open {}

@Component
@Profile(1)
class Number {}

@Profile("dev")
class Plain {
    @Profile("x")
    void m() {}

    @Profile("x")
    Int field;
}

@Configuration
class Config {
    @Bean
    @Profile("")
    Plain plain() { return new Plain(); }

    @Bean("same")
    @Profile("a")
    Plain one() { return new Plain(); }

    @Bean("same")
    Plain two() { return new Plain(); }

    @Bean
    @ConfigurationProperties("x")
    Plain three() { return new Plain(); }
}

class Later {}

@ConfigurationProperties
class NoPrefix {}

@ConfigurationProperties("App.Mail")
class BadPrefix {}

@ConfigurationProperties("a.")
class DotPrefix {}

@ConfigurationProperties("a")
interface Face {}

@ConfigurationProperties("a")
abstract class Abstract {}

record NoArg(Int n) {}

class NeedsArg {
    NeedsArg(Int n) {}
}

@ConfigurationProperties("types")
record Types(NoArg ok, NeedsArg bad, Map<Int, String> keys, List<NeedsArg> list, Object any, Plain plain) {}

@ConfigurationProperties("types")
class Fields {
    private NeedsArg hidden;
    private NeedsArg shown;

    public NeedsArg getShown() { return shown; }
}
