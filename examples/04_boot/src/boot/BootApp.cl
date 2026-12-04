entry boot.BootApp;

import coil.boot.CoilApplication;
import coil.boot.Application;
import coil.Logger;

import coil.util.List;

@Logger
@Application
public class BootApp {

    void main(Int argc, List<String> argv) {
        CoilApplication.run(BootApp.class, argc, argv);
        log.info("---BootApp started; run() returned without blocking---");
    }
}
