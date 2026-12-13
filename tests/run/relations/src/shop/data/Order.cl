module shop.data;

import coil.data.CascadeType;
import coil.data.Entity;
import coil.data.FetchType;
import coil.data.GeneratedValue;
import coil.data.Id;
import coil.data.JoinColumn;
import coil.data.JoinTable;
import coil.data.ManyToMany;
import coil.data.ManyToOne;
import coil.data.OneToMany;
import coil.data.OneToOne;
import coil.data.Table;
import coil.util.List;
import coil.util.Set;

@Entity
@Table(name = "shop_order")
public class Order {
    @Id
    @GeneratedValue
    public Int id;
    public String title;
    @ManyToOne(optional = false, fetch = FetchType.LAZY)
    @JoinColumn(name = "buyer")
    public Customer customer;
    @OneToMany(mappedBy = "order", cascade = {CascadeType.PERSIST, CascadeType.REMOVE})
    public List<Line> lines = new List<>();
    @OneToOne(cascade = CascadeType.ALL)
    public Receipt receipt;
    @ManyToMany
    @JoinTable(name = "order_tag", joinColumns = @JoinColumn(name = "order_id"),
               inverseJoinColumns = {@JoinColumn(name = "tag_id")})
    public Set<Tag> tags = new Set<>();

    public Order() {}

    public Order(String title) { this.title = title; }

    public String toString() { return title + lines + tags + (receipt != null); }
}
