module h;

import coil.Getter;

@Getter
public class Order {
    private String owner;
    private Boolean open;
    String note;
    private Customer parent;

    public Order(String owner, Boolean open, Customer parent) {
        this.owner = owner;
        this.open = open;
        this.parent = parent;
        this.note = "note of " + owner;
    }
}
