module c;

import coil.Getter;
import coil.Setter;
import coil.data.Column;
import coil.data.Embeddable;

@Embeddable
@Getter @Setter
public class Address {
    @Column(length = 40)
    private String city;
    private String street;
    private Point at;

    public Address() {}
    public Address(String city, String street, Point at) {
        this.city = city;
        this.street = street;
        this.at = at;
    }
    public String toString() { return city + ", " + street + " @ " + at; }
}
