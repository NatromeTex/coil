module t;

import coil.http.HttpStatus;
import coil.web.ResponseStatus;

public class Problems {
    public static class OrderProblem extends RuntimeException {
        private Int order;
        public OrderProblem(Int order, String message) {
            super(message);
            this.order = order;
        }
        public Int getOrder() { return order; }
    }
    public static class LateOrder extends OrderProblem {
        public LateOrder(Int order) { super(order, "late"); }
    }
    public static class Checked extends Exception {
        public Checked(String message, Throwable cause) { super(message, cause); }
    }
    /* inherits NotFound's status */
    public static class NoSuchItem extends NotFound {
        public NoSuchItem() { super("no item"); }
    }
    @ResponseStatus(code = HttpStatus.CONFLICT, reason = "already there")
    public static class Duplicate extends RuntimeException {}
    public static class Unhandled extends RuntimeException {
        public Unhandled(String message, Throwable cause) { super(message, cause); }
    }
    public static class Breaks extends RuntimeException {}
}
