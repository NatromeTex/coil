module c;

import coil.Getter;
import coil.Setter;
import coil.data.Entity;
import coil.data.ManyToOne;

@Entity
@Getter @Setter
public class Visit extends Base {
    @ManyToOne
    private Shop shop;

    public Visit() {}
    public Visit(Shop shop) { this.shop = shop; }
}
