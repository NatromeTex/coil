module z;

import coil.Getter;
import coil.Setter;
import coil.data.Column;
import coil.data.Entity;
import coil.data.GeneratedValue;
import coil.data.Id;
import coil.data.ManyToOne;

@Entity
@Getter @Setter
public abstract class Animal {
    @Id @GeneratedValue
    private Int id;
    @Column(nullable = false)
    private String name;
    @ManyToOne
    private Keeper keeper;

    public String sound() { return "?"; }
}
