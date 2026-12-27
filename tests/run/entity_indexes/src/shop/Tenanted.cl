module shop;

import coil.Getter;
import coil.Setter;
import coil.data.MappedSuperclass;

@MappedSuperclass
@Getter
@Setter
public abstract class Tenanted {
    private String tenant;
}
