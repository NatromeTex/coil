module e;

import coil.data.Entity;
import coil.data.GeneratedValue;
import coil.data.Id;

@Entity
public class Item {
    @Id
    @GeneratedValue
    public Int id;
    public Int size;
    public String checkIn;
    public String order;
    public String organd;

    public Item() {}
    public Item(Int size, String c) { this.size = size; this.checkIn = c; this.order = c; }
    public Boolean equals(Object o) { return o instanceof Item; }
}
