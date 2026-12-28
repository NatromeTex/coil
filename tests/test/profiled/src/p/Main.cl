entry p.Main;

import coil.boot.Application;
import coil.boot.CoilApplication;
import coil.boot.Component;
import coil.boot.Configuration;
import coil.boot.Bean;
import coil.boot.ConfigurationProperties;
import coil.boot.Profile;
import coil.boot.Scheduled;
import coil.boot.Autowired;
import coil.Getter;
import coil.Setter;
import coil.data.Entity;
import coil.data.Id;
import coil.data.JpaRepository;
import coil.http.HttpStatus;
import coil.http.ResponseEntity;
import coil.util.List;
import coil.web.ExceptionHandler;
import coil.web.RestController;
import coil.web.RestControllerAdvice;
import coil.web.httpMethod.Get;

@Application
public class Main {
    public static void main() { CoilApplication.run(Main.class); }
}

@Getter
@Setter
@Component
@ConfigurationProperties("app")
class AppProperties {
    private String name;
    private List<Int> sizes;
}

@RestController
class StableController {
    private final AppProperties app;
    private final Greeting greeting;

    StableController(AppProperties app, Greeting greeting) {
        this.app = app;
        this.greeting = greeting;
    }

    @Get("/name")
    public String name() { return greeting.text() + " " + app.getName() + " " + app.getSizes(); }

    @Get("/fail")
    public String fail() { throw new IllegalStateException("failed"); }
}

@RestController
@Profile("beta")
class BetaController {
    @Autowired
    private Ticks counter;

    @Get("/beta")
    public String beta() { return "beta"; }

    @Get("/ticks")
    public Boolean ticks() { return counter.count > 0; }
}

@RestControllerAdvice
@Profile("beta & !quiet")
class BetaAdvice {
    @ExceptionHandler
    public ResponseEntity<String> failed(IllegalStateException e) {
        return new ResponseEntity<>("advised: " + e.getMessage(), HttpStatus.CONFLICT);
    }
}

@Component
@Profile("beta")
class Ticks {
    Int count = 0;

    @Scheduled(fixedRate = 5)
    public void tick() { count = count + 1; }
}

interface Greeting {
    String text();
}

class Hello implements Greeting {
    public String text() { return "hello"; }
}

class Hey implements Greeting {
    public String text() { return "hey"; }
}

@Configuration
class Greetings {
    @Bean
    @Profile("beta")
    public Greeting hey() { return new Hey(); }

    @Bean
    @Profile("default")
    public Greeting hello() { return new Hello(); }
}

@Entity
class Note {
    @Id
    private Int id;

    public Note() {}
}

interface NoteRepository extends JpaRepository<Note, Int> {}
