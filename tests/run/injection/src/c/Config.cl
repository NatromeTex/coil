module c;

import coil.boot.Bean;
import coil.boot.Configuration;
import coil.boot.Value;
import coil.security.BCryptPasswordEncoder;
import coil.security.PasswordEncoder;

@Configuration
public class Config {
    @Bean
    public PasswordEncoder passwordEncoder() {
        return new BCryptPasswordEncoder(4);
    }

    @Bean("label")
    public Label shopLabel(@Value("${shop.title}") String name, Store store) {
        return new Label(name + " with " + store.count() + " items");
    }

    @Bean
    public static Label otherLabel() {
        return new Label("other");
    }
}
