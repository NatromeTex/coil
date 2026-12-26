module t;

import coil.http.HttpStatus;
import coil.http.Request;
import coil.http.ResponseEntity;
import coil.util.Map;
import coil.web.ExceptionHandler;
import coil.web.ResponseStatus;
import coil.web.RestControllerAdvice;

@RestControllerAdvice
public class Advice {
    @ExceptionHandler(Problems.OrderProblem.class)
    public ResponseEntity<String> order(Problems.OrderProblem e, Request request) {
        return new ResponseEntity<String>("advice: " + e.getMessage() + " at " + request.getRequestURI(), 422)
            .header("X-Order", "" + e.getOrder());
    }

    /* The closer class wins, whatever the order of the methods. */
    @ExceptionHandler
    @ResponseStatus(HttpStatus.GONE)
    public Map<String, Int> late(Problems.LateOrder e) {
        return Map.of("late", e.getOrder());
    }

    @ExceptionHandler({IllegalArgumentException.class, ArithmeticException.class})
    @ResponseStatus(HttpStatus.BAD_REQUEST)
    public String wrong(RuntimeException e) {
        return "wrong: " + e;
    }

    @ExceptionHandler(HttpMessageNotReadableException.class)
    @ResponseStatus(HttpStatus.BAD_REQUEST)
    public String unreadable(HttpMessageNotReadableException e) {
        return "unreadable: " + e.getMessage();
    }

    @ExceptionHandler(NoHandlerFoundException.class)
    @ResponseStatus(HttpStatus.NOT_FOUND)
    public String nothing(NoHandlerFoundException e) {
        return "nothing here: " + e.getMessage();
    }

    @ExceptionHandler(Problems.Breaks.class)
    public String breaks(Problems.Breaks e) {
        throw new IllegalStateException("the handler fails, too");
    }

    @ExceptionHandler(IndexOutOfBoundsException.class)
    @ResponseStatus(code = HttpStatus.NOT_IMPLEMENTED, reason = "out of reach")
    public void index(IndexOutOfBoundsException e) {}
}
