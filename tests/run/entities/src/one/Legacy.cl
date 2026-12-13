module one;

import coil.data.Entity;
import coil.data.Id;

// The second application doesn't have this one: its table stays.
@Entity
public class Legacy {
    @Id
    String code;
}
