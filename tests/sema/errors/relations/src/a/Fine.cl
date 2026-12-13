module a;

import coil.data.Entity;
import coil.data.Id;
import coil.data.ManyToMany;
import coil.data.ManyToOne;
import coil.util.List;

@Entity
public class Fine {
    @Id
    public Int id;
    @ManyToOne
    public Third third;
    @ManyToMany
    public List<Third> thirds;
}
