entry t.Main;

import coil.boot.Component;
import coil.util.List;
import coil.web.RestClient;

@Component
class Secret {}

public class Main {
    static void main() {
        RestClient client = RestClient.create();
        Secret s = client.get().uri("http://localhost/").retrieve().body(Secret.class);
        client.get().contentType("text/plain");
        client.post().body("x").retrieve();
        client.get().body("x");
        RestClient made = new RestClient();
        client.get().uri("/").retrieve().toEntity(Secret.class);
    }
}
