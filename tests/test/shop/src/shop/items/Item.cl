module shop.items;

import coil.Getter;
import coil.Setter;
import coil.data.Entity;
import coil.data.GeneratedValue;
import coil.data.Id;

@Getter
@Setter
@Entity
public class Item {
    @Id
    @GeneratedValue
    private Int id;
    private String name;
    private Double price;

    public Item() {}

    public Item(String name, Double price) {
        this.name = name;
        this.price = price;
    }

    public String toString() { return "Item(" + name + ", " + price + ")"; }
}
