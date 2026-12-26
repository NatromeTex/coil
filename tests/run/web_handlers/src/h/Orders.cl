module h;

import coil.Logger;
import coil.boot.Service;
import coil.security.PostAuthorize;
import coil.security.PreAuthorize;
import coil.util.Optional;

@Service
@Logger
public class Orders {
    @PostAuthorize("returnObject == null or returnObject.owner == authentication.name")
    public Order find(String owner) {
        log.info("looked for {}", owner);
        return owner.equals("nobody") ? null : new Order(owner, true, null);
    }

    @PostAuthorize("returnObject.isPresent() and returnObject.get().owner == authentication.name or hasRole('ADMIN')")
    public Optional<Order> maybe(String owner) {
        return Optional.of(new Order(owner, true, null));
    }

    @PreAuthorize("#order.open and #order.parent.getOwner() == authentication.name and '#none' != #order.note")
    @PostAuthorize("returnObject != 'secret'")
    public String close(Order order, String answer) {
        return answer;
    }

    @PostAuthorize("hasRole('ADMIN')")
    public void sweep() {
        log.info("swept");
    }
}
