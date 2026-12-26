entry e.Main;

import coil.Getter;
import coil.boot.Service;
import coil.security.EnableMethodSecurity;
import coil.security.PostAuthorize;
import coil.security.PreAuthorize;
import coil.security.Secured;

@Getter
class Order {
    private String owner;
    private Int count;
    static Int made;
}

@EnableMethodSecurity(securedEnabled = true)
@Service
public class Main {
    @PreAuthorize("returnObject.owner == 'a'")
    public Order early() { return new Order(); }

    @PostAuthorize("returnObject == null")
    public void nothing() {}

    @PostAuthorize("returnObject.price > 1")
    public Order noProperty() { return new Order(); }

    @PostAuthorize("returnObject.owner.length == 1")
    public Order ofText() { return new Order(); }

    @PreAuthorize("#order.made == 1 or #order.owner() == 'a' or #ordr == null or '#fine' == #order.getOwner()")
    public void stat(Order order) {}

    @PostAuthorize
    public Int none() { return 1; }

    @PostAuthorize("true")
    @PostAuthorize("false")
    public Int twice() { return 1; }

    // Both are fine.
    @Secured("ROLE_A")
    @PostAuthorize("returnObject.count == 3")
    public Order both() { return new Order(); }

    static void main() {}
}
