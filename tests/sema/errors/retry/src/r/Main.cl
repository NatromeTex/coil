entry r.Main;

import coil.boot.Application;
import coil.boot.Component;
import coil.boot.Recover;
import coil.boot.Retryable;

@Application
public class Main {
    void main() {}
}

@Component
class Bad {
    @Retryable(maxAttempts = 0)
    public void none() {}

    @Retryable(retryFor = String.class)
    public void notAnException() {}

    @Retryable(multiplier = 0.5, attempts = 2)
    public void unknown() {}

    @Retryable
    public static void onStatic() {}

    @Retryable
    public String one(Int n) { return "a"; }

    @Recover
    public String wrongParameters(RuntimeException e, String n) { return "b"; }

    @Recover
    public String first(RuntimeException e, Int n) { return "b"; }

    @Recover
    public String second(RuntimeException e, Int n) { return "b"; }

    @Retryable
    @Recover
    public void both() {}
}

class NotAComponent {
    @Retryable
    public void f() {}
}
