entry t.Main;

import coil.Logger;
import coil.util.Optional;
import coil.util.Set;

@Logger
public class Main {
    static Optional<String> find(Int id) {
        if (id == 1) return Optional.of("one");
        return Optional.empty();
    }

    static String need(Int id) throws Missing {
        return find(id).orElseThrow(() -> new Missing("no " + id));
    }

    static String nothing(String s) { return null; }

    static void main() {
        Optional<String> one = find(1);
        Optional<String> none = find(2);
        log.info("{} {} {} {}", one, none, one.isPresent(), none.isEmpty());
        log.info("{} {}", one.get(), none.orElse("other"));
        log.info("{} {}", none.orElse(null), none.orElseGet(() -> "made"));
        log.info("{} {}", one.map(s -> s.length()), none.map(s -> s.length()));
        log.info("{} {}", one.map(s -> nothing(s)).isPresent(), one.flatMap(s -> Optional.of(s + "!")));
        log.info("{} {}", one.filter(s -> s.startsWith("o")), one.filter(s -> s.isEmpty()));
        one.ifPresent(s -> log.info("present {}", s));
        none.ifPresent(s -> log.info("never"));
        none.ifPresentOrElse(s -> log.info("never"), () -> log.info("absent"));
        log.info("{} {}", one.equals(Optional.of("one")), one.equals(none));
        Optional<Int> empty = Optional.empty();
        Set<Optional<Int>> set = Set.of(Optional.of(1), empty);
        log.info("{} {}", set.contains(Optional.of(1)), set.contains(Optional.of(2)));
        try {
            log.info(need(1));
            log.info(need(2));
        } catch (Missing e) {
            log.info("{}", e);
        }
        try {
            none.get();
        } catch (RuntimeException e) {
            log.info("{}", e);
        }
        try {
            String s = null;
            Optional.of(s);
        } catch (NullPointerException e) {
            log.info("{}", e);
        }
    }
}
