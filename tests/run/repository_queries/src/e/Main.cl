entry e.Main;

import coil.Logger;
import coil.boot.Application;
import coil.boot.Autowired;
import coil.boot.CoilApplication;
import coil.boot.PostConstruct;
import coil.data.PageRequest;
import coil.util.List;
import coil.util.Set;

@Logger
@Application
public class Main {
    @Autowired
    Base base;
    @Autowired
    ItemRepository items;
    @Autowired
    OnlyRepository onlys;

    static void main() {
        CoilApplication.run(Main.class).close();
        Base own = new Base();
        log.info("{}", own.echo("no container"));
    }

    @PostConstruct
    void go() {
        log.info("{} {}", base.echo("x"), base.sum(List.of(1, 2, 3)));
        items.save(new Item(9, "Z"));
        log.info("{}", items.findByCheckInAndOrderOrOrgandIsNull("a", "b").size());
        log.info("{}", items.findByCheckInIn(Set.of("Z")).size());
        log.info("{}", items.findByOrderIgnoreCaseInOrderByOrderDescSize(List.of("z")).size());
        log.info("{}", items.findItemsBySizeNot(null).size());
        log.info("{}", items.findFirst3BySizeGreaterThan(0, PageRequest.of(0, 1)).getTotalElements());
        log.info("{}", items.findFirst3BySizeGreaterThan(0, PageRequest.of(1, 2)));
        log.info("{}", items.findAllByCheckInNotLikeAllIgnoreCase("%z%").size());
        log.info("{}", onlys.save(new Only()).id);
        log.info("{}", onlys.save(onlys.findById(1).get()).id);
        try {
            items.cast(List.of(1), 0);
        } catch (DataAccessException e) {
            log.info("{}", e.getMessage());
        }
    }
}
