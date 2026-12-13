module shop.data;

import coil.data.Entity;
import coil.data.GeneratedValue;
import coil.data.Id;
import coil.data.ManyToMany;
import coil.util.List;

@Entity
public class Tag {
    @Id
    @GeneratedValue
    public Int id;
    public String label;
    @ManyToMany(mappedBy = "tags")
    public List<Order> orders;

    public Tag() {}

    public Tag(String label) { this.label = label; }

    public String toString() { return "#" + label; }
}
