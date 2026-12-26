module c;

import coil.Getter;
import coil.Setter;
import coil.data.GeneratedValue;
import coil.data.Id;
import coil.data.MappedSuperclass;
import coil.util.DateTime;

@MappedSuperclass
@Getter @Setter
public abstract class Base {
    @Id @GeneratedValue
    private Int id;
    private DateTime created;
}
