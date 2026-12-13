module one;

import coil.data.Entity;
import coil.data.GeneratedValue;
import coil.data.Id;

@Entity
public class User {
    @Id
    @GeneratedValue
    Int id;
    String name;
}
