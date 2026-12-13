module two;

import coil.Getter;
import coil.Logger;
import coil.Setter;
import coil.data.Column;
import coil.data.Entity;
import coil.data.GeneratedValue;
import coil.data.GenerationType;
import coil.data.Id;

@Entity
@Getter
@Setter
@Logger
public class User {
    static final Int MAX = 10;

    @Id
    @GeneratedValue(strategy = GenerationType.IDENTITY)
    private Int id;
    private String name;
    @Column(name = "emailAddress", unique = true, length = 100)
    private String email;
}
