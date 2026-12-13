module shop.data;

import coil.data.Entity;
import coil.data.Id;

@Entity
public class Country {
    @Id
    public String code;
    public String name;

    public Country() {}

    public Country(String code, String name) {
        this.code = code;
        this.name = name;
    }

    public String toString() { return name; }
}
