entry generics.Generics;

import coil.Logger;
import coil.util.List;

@Logger
public class Generics {

    void main(Int argc, List<String> argv) {
        log.info("argc = " + argc);

        Int i = 0;
        while (i < argv.size()) {
            log.info("arg: " + argv.get(i));
            i = i + 1;
        }

        List<String> names = new List<String>();
        names.add("coil");
        names.add("spring");
        log.info("names: " + names.size());
    }
}
