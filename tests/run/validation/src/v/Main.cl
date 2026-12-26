entry v.Main;

import coil.Logger;
import coil.boot.Application;
import coil.boot.ApplicationContext;
import coil.boot.CoilApplication;
import coil.util.List;
import coil.util.Set;
import coil.validation.ConstraintViolation;

@Application
@Logger
public class Main {
    static void show(String what, ConstraintViolationException e) {
        log.info("{}: {}", what, e.getMessage());
        for (ConstraintViolation v : e.getConstraintViolations()) {
            log.info("  {} | {} | {}", v.getPropertyPath(), v.getMessage(), v.getInvalidValue());
        }
    }

    void main() {
        ApplicationContext ctx = CoilApplication.run(Main.class);
        Customers customers = ctx.getBean(Customers.class);
        Customer c = new Customer();
        c.setName(" ");
        c.setEmail("x@");
        try {
            customers.save(c);
        } catch (ConstraintViolationException e) {
            show("save", e);
        }
        c.setName("Ann");
        c.setEmail("ann@example.com");
        c = customers.save(c);
        c.setName(null);
        try {
            customers.save(c);
        } catch (ValidationException e) {
            log.info("update: {}", e.getMessage());
        }
        log.info("stored {}: {}", customers.count(), customers.findAll().get(0).getName());

        Shapes.Checker checker = ctx.getBean(Shapes.Checker.class);
        Shapes.Box<Int> box = new Shapes.Box<Int>();
        box.shapes = List.of(new Shapes.Circle("a", 1.0), new Shapes.Circle("", -1.0), new Shapes.Plain());
        try {
            checker.box(box);
        } catch (ConstraintViolationException e) {
            show("box", e);
        }
        log.info("null is valid: {}", checker.box(null));
        log.info("sum {} {}", checker.sum(-1, 5), checker.sum(2, null));
        try {
            checker.sum(null, 6);
        } catch (ConstraintViolationException e) {
            show("sum", e);
        }
        try {
            checker.count(Set.of(), new Int[] {1, 2, 3});
        } catch (ConstraintViolationException e) {
            show("count", e);
        }
    }
}
