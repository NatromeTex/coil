module z;

import coil.Getter;
import coil.Setter;
import coil.data.DiscriminatorValue;
import coil.data.Entity;

@Entity
@DiscriminatorValue("it's a puppy")
@Getter @Setter
public class Puppy extends Dog {
    private String toy;

    public Puppy() {}
    public Puppy(String name, String toy) {
        super(name, 0);
        this.toy = toy;
    }
    @Override
    public String sound() { return "wif"; }
}
