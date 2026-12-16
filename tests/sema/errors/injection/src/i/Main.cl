entry i.Main;

import coil.boot.Application;
import coil.boot.Autowired;
import coil.boot.Bean;
import coil.boot.Component;
import coil.boot.Configuration;
import coil.boot.Primary;
import coil.boot.Qualifier;
import coil.boot.Value;

interface Shape {
    Int sides();
}

@Component
class Square implements Shape {
    public Int sides() { return 4; }
}

@Component
class Triangle implements Shape {
    public Int sides() { return 3; }
}

@Application
public class Main {
    private final Shape shape;

    public Main(Shape shape) {
        this.shape = shape;
    }

    void swap(Shape other) {
        this.shape = other;
    }

    static void main() {
    }
}

@Component
class Picky {
    Picky(@Qualifier("circle") Shape a, @Qualifier("square") Square b, @Qualifier("triangle") Square c) {
    }
}

@Component
class TwoWays {
    @Autowired
    TwoWays(Square s) {
    }

    @Autowired
    TwoWays(Triangle t) {
    }
}

@Component
class Many {
    Many(Square s) {
    }

    Many(Triangle t) {
    }
}

class Plain {
    Plain(@Qualifier("square") Shape s, @Value("${x}") Int x) {
    }
}

@Configuration
class Config {
    @Bean
    Int number() {
        return 1;
    }

    @Primary
    Square another() {
        return new Square();
    }

    @Bean("square")
    Square duplicate() {
        return new Square();
    }

    @Bean
    String text(@Value("${missing.type}") Shape s) {
        return "x";
    }
}

class NotComponent {
    @Bean
    Square square() {
        return new Square();
    }
}

@Component
class Cycle1 {
    Cycle1(Cycle2 other) {
    }
}

@Component
class Cycle2 {
    Cycle2(Cycle1 other) {
    }
}
