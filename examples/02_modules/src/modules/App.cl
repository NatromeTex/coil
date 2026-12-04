entry modules.App;

import coil.Logger;

import modules.constants.Greetings;
import modules.math.Calculator;

@Logger
public class App {

    void main() {
        log.info(Greetings.WELCOME);
        log.info("square of 7 is " + Calculator.square(7));
    }
}
