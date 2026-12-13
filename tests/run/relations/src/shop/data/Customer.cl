module shop.data;

import coil.data.CascadeType;
import coil.data.Entity;
import coil.data.GeneratedValue;
import coil.data.Id;
import coil.data.ManyToOne;
import coil.data.OneToMany;
import coil.util.List;

@Entity
public class Customer {
    @Id
    @GeneratedValue
    public Int id;
    public String name;
    @ManyToOne
    public Country country;
    @OneToMany(mappedBy = "customer", cascade = CascadeType.ALL, orphanRemoval = true)
    public List<Order> orders = new List<>();

    public Customer() {}

    public Customer(String name, Country country) {
        this.name = name;
        this.country = country;
    }

    public String toString() { return name + "/" + country + " " + orders; }
}
