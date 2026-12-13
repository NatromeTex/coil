module shop.data;

import coil.data.Entity;
import coil.data.Id;

// The program chooses the ids.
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

    public String toString() { return code + "=" + name; }
}
