module a;

import coil.data.Entity;
import coil.data.Id;
import coil.data.ManyToOne;

@Entity
public class Cycle {
    @Id
    public Int id;
    @ManyToOne
    public Cycle parent;
}
