module a;

import coil.data.Entity;
import coil.data.Id;
import coil.data.ManyToMany;
import coil.data.ManyToOne;
import coil.data.OneToMany;
import coil.util.List;

@Entity
public class Other {
    @Id
    public Int id;
    @ManyToOne
    public Wrong wrong;
    @ManyToMany(mappedBy = "good")
    public List<Wrong> wrongs;
}
