module t;

import coil.web.ExceptionHandler;
import coil.web.RestController;
import coil.web.httpMethod.Get;

/* A controller's own handlers come before the advice. */
@RestController
public class Local {
    @Get("/local")
    public String local() { throw new Problems.LateOrder(8); }
    @Get("/local/argument")
    public String argument() { throw new IllegalArgumentException("to the advice"); }

    @ExceptionHandler(Problems.OrderProblem.class)
    public String mine(Problems.OrderProblem e) { return "local: " + e.getOrder(); }
}
