entry main.CoilExampleService;

import coil.boot.CoilApplication;
import coil.boot.Application;
import coil.Logger;

import coil.util.List;

@Logger
@Application
public class CoilExampleService {

    void main(Int argc, List<String> argv){
        CoilApplication.run(CoilExampleService.class, argc, argv);
        log.info("---CoilExampleService initialised---");
    }
}