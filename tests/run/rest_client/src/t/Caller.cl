module t;

import coil.Logger;
import coil.boot.Autowired;
import coil.boot.Component;
import coil.http.HttpMethod;
import coil.web.MediaType;
import coil.http.ResponseEntity;
import coil.json.TypeReference;
import coil.util.List;
import coil.util.Map;
import coil.web.RestClient;

@Component
@Logger
public class Caller {
    @Autowired
    private RestClient.Builder builder;

    @Autowired
    private Fetcher fetcher;

    private RestClient client;
    private Int calls = 0;

    public void run(String port) {
        String base = "http://127.0.0.1:" + port;
        this.client = builder.baseUrl(base).defaultHeader("X-Tag", "default").build();

        List<Book> books = client.get().uri("/api/books").retrieve().body(new TypeReference<List<Book>>() {});
        log.info("{}", books);

        ResponseEntity<Book> made = client.post().uri("/api/books").body(new Book("Ulysses", 1922)).retrieve()
            .toEntity(Book.class);
        log.info("{} {} {}", made.getStatusCode(), made.getBody(), made.getHeaders().get("X-Sent-Type"));

        // Each value is one part of the URL, whatever it holds.
        log.info("{}", client.get().uri("/api/echo/{a}/{b}?q={q}", "x y", "50%?#", "a&b=c").retrieve()
            .body(String.class));
        try {
            client.get().uri("/api/echo/{a}/{b}", "one");
        } catch (IllegalArgumentException e) {
            log.info("{}", e.getMessage());
        }

        log.info("{}", client.post().uri("/api/form").contentType(MediaType.APPLICATION_FORM_URLENCODED_VALUE)
            .body(Map.of("name", "Ada Lovelace", "note", "1+1=2&more")).retrieve().body(String.class));
        log.info("{}", client.put().uri("/api/text").header("X-Tag", "mine").accept("text/plain").body("plain words")
            .retrieve().body(String.class));
        log.info("{}", client.method(HttpMethod.PUT).uri("/api/text").body("again").retrieve().body(String.class));

        ResponseEntity<Object> gone = client.delete().uri("/api/books/{id}", 7).retrieve().toBodilessEntity();
        log.info("delete {}", gone.getStatusCode());
        log.info("head {}", client.head().uri("/api/books").retrieve().toBodilessEntity().getStatusCode());

        this.failures(base);

        for (Int i = 0; i < 200; i++) {
            if (client.get().uri("/api/status/200").retrieve().body(String.class) == "status 200") {
                this.calls++;
            }
        }
        log.info("calls {}", this.calls);
        log.info("static {}", RestClient.create().get().uri(base + "/api/status/200").retrieve().body(String.class));
        log.info("based {}", RestClient.create(base + "/api/").get().uri("status/201").retrieve().body(String.class));
        log.info("fetched {}", fetcher.fetch(base + "/api/status/202"));
    }

    private void failures(String base) {
        try {
            client.get().uri("/api/status/404").header("Authorization", "Bearer secret").retrieve().body(String.class);
        } catch (HttpClientErrorException e) {
            log.info("{}", e.getMessage());
            log.info("{} {} {}", e.getStatusCode(), e.getResponseBodyAsString(), e.getResponseHeaders().get("X-Why"));
        }
        try {
            client.get().uri("/api/status/503").retrieve().toBodilessEntity();
        } catch (HttpServerErrorException e) {
            log.info("{}", e.getMessage());
        }
        try {
            client.get().uri("/api/status/409").retrieve().body(Book.class);
        } catch (RestClientResponseException e) {
            log.info("caught as the parent: {}", e.getStatusCode());
        }
        String handled = client.get().uri("/api/status/418").retrieve()
            .onStatus(status -> status == 418, answer -> log.info("handled {}", answer.getStatusCode()))
            .body(String.class);
        log.info("{}", handled);
        try {
            client.get().uri("/api/status/200").retrieve()
                .onStatus(status -> status == 200, answer -> {
                    throw new IllegalStateException("refused " + answer.getBody());
                })
                .body(String.class);
        } catch (IllegalStateException e) {
            log.info("{}", e.getMessage());
        }
        try {
            client.get().uri("/api/status/200").retrieve().body(Book.class);
        } catch (RestClientException e) {
            log.info("{}", e.getMessage());
        }
        try {
            client.get().uri("/api/books").header("X-Evil", "a\r\nX-Injected: 1");
        } catch (IllegalArgumentException e) {
            log.info("{}", e.getMessage());
        }
        try {
            client.get().uri("/api/books").header("Bad Name", "v");
        } catch (IllegalArgumentException e) {
            log.info("{}", e.getMessage());
        }
        try {
            RestClient.create().get().uri("http://127.0.0.1:1/nothing?token=abc").retrieve().body(String.class);
        } catch (ResourceAccessException e) {
            String why = e.getMessage();
            log.info("{}", why.substring(0, why.indexOf("nothing") + 8)); // the rest is the system's wording
        }
    }
}
