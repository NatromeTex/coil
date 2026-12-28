module shop;

import coil.Getter;
import coil.Setter;
import coil.boot.ConfigurationProperties;
import coil.util.Duration;
import coil.util.List;
import coil.util.Map;

enum Level { LOW, HIGH }

record Server(String host, Int port) {}

@Getter
@Setter
class Tls {
    private Boolean enabled = false;
    private String version = "1.3";
}

class Base {
    protected String host;
}

@Getter
@Setter
@ConfigurationProperties(prefix = "mail")
public class MailProperties extends Base {
    private Int maxSize = 1;
    private Int minSize = 1;
    private Duration retryDelay;
    private List<String> to;
    private Level level;
    private Tls tls;
    private Tls other;
    private Map<String, String> headers;
    private List<Server> servers = List.of();
    private Map<String, Server> zones;
    private final String fixed = "fixed";

    public String show() {
        return host + " " + maxSize + " " + minSize + " " + retryDelay + " " + to + " " + level + " " + tls.isEnabled() + "/"
            + tls.getVersion() + " " + (other == null) + " " + headers + " " + servers + " " + zones + " " + fixed;
    }
}
