module z;

import coil.Getter;
import coil.Setter;
import coil.data.CascadeType;
import coil.data.Entity;
import coil.data.GeneratedValue;
import coil.data.Id;
import coil.data.OneToMany;
import coil.util.List;

@Entity
@Getter @Setter
public class Keeper {
    @Id @GeneratedValue
    private Int id;
    private String name;
    @OneToMany(mappedBy = "keeper", cascade = CascadeType.ALL)
    private List<Animal> animals;

    public Keeper() {}
    public Keeper(String name) { this.name = name; }
}
