module t;

import coil.boot.Component;
import coil.web.RestClient;

// Calls don't change the component, so requests through it run at once.
@Component
public class Fetcher {
    private final RestClient client = RestClient.create();

    public String fetch(String url) {
        return client.get().uri(url).retrieve().body(String.class);
    }
}
