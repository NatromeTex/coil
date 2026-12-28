entry t.Main;

import coil.boot.Bean;
import coil.boot.Configuration;
import coil.data.Direction;

// These crashed the compiler.
@Configuration
public class Main {
    @Bean
    void bean() {
    }

    static void main() {
        var c = Direction.class;
    }
}
