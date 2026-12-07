module t;

import coil.Getter;
import coil.Setter;
import coil.util.List;
import coil.util.Map;

// Lombok accessors: Jackson reads "name" through setName.
@Getter
@Setter
public class Person {
    private String name;
    private Int age;
    private Boolean admin;
    private Char initial;
    private Double score;
    private List<String> tags;
    private Map<String, Int> counts;
    private Address address;
    public String nick = "none";

    // A setter-only property.
    public void setFullName(String full) {
        this.name = "full:" + full;
    }
}
