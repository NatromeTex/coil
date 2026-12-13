module x;

// Checked: an Exception that is not a RuntimeException.
class ConfigException extends Exception {
    private String key;
    public ConfigException(String key, Throwable cause) {
        super("bad config '" + key + "'", cause);
        this.key = key;
    }
    public String getKey() { return key; }
}

class DomainException extends RuntimeException {
    protected String domain = "shop";
    private Int code = 1;
    public DomainException(String message) { super(message); }
    public DomainException() { this("domain error"); }
    public String describe() { return "domain " + domain + "/" + code; }
    public String where() { return "domain"; }
}

class HttpException extends RuntimeException {
    protected Int status = 500;
    private Int code = 2;
    public HttpException(Int status) {
        super("HTTP " + status);
        this.status = status;
    }
    public Int getStatus() { return status; }
    public String where() { return "http"; }
    public Int httpCode() { return code; }
    public String toString() { return "[" + status + "] " + super.toString(); }
}

// Several superclasses: one shared Throwable, constructed by the first.
class NotFound extends DomainException, HttpException {
    private String what;
    public NotFound(String what) {
        super(what + " not found");
        HttpException.super(404);
        this.what = what;
    }
    // both superclasses have one
    public String where() { return DomainException.super.where() + "+" + HttpException.super.where() + " " + what; }
}

class UserNotFound extends NotFound {
    public UserNotFound(Int id) { super("user " + id); }
}

// Constructor calls in any order, and an implicit super().
class Teapot extends HttpException, DomainException {
    public Teapot() { HttpException.super(418); }
    public String where() { return "kitchen of " + domain; }
}

class Silent extends Exception {
    public String getMessage() { return "overridden"; }
}

abstract class Retryable extends Exception {
    public Retryable(String m) { super(m); }
    public abstract Int delay();
}

class Busy extends Retryable {
    public Busy() { super("busy"); }
    public Int delay() { return 3; }
}
