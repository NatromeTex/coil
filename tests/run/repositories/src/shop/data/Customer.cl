module shop.data;

import coil.Getter;
import coil.Setter;
import coil.data.Column;
import coil.data.Entity;
import coil.data.GeneratedValue;
import coil.data.Id;
import coil.util.Date;
import coil.util.DateTime;
import coil.util.Instant;
import coil.util.UUID;

@Entity
@Getter
@Setter
public class Customer {
    @Id
    @GeneratedValue
    private Int id;
    @Column(unique = true)
    private String email;
    @Column(name = "full_name")
    private String name;
    private Int age;
    private Double balance;
    private Boolean active;
    private Char grade;
    private Date birthday;
    private DateTime lastSeen;
    private Instant joined;
    private UUID token;
    private Float score;

    public Customer() {}

    public Customer(String email, String name, Int age) {
        this.email = email;
        this.name = name;
        this.age = age;
        this.active = true;
    }

    public String toString() {
        return "#" + id + " " + name + " (" + age + ")";
    }
}
