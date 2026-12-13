module shop.data;

import coil.data.Entity;
import coil.data.GeneratedValue;
import coil.data.Id;
import coil.data.ManyToOne;

@Entity
public class Line {
    @Id
    @GeneratedValue
    public Int id;
    public String product;
    public Int amount;
    @ManyToOne
    public Order order;

    public Line() {}

    public Line(String product, Int amount) {
        this.product = product;
        this.amount = amount;
    }

    public String toString() { return amount + "x" + product; }
}
