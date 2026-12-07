entry main.CalculatorService;

import coil.Logger;
import coil.boot.Application;
import coil.boot.CoilApplication;

import coil.util.List;

@Logger
@Application
public class CalculatorService {

    void main(Int argc, List<String> argv) {
        CoilApplication.run(CalculatorService.class, argc, argv);
        log.info("---CalculatorService Initialised---");
    }
}