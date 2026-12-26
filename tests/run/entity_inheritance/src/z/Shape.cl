module z;

import coil.Getter;
import coil.Setter;
import coil.data.Entity;
import coil.data.Id;
import coil.data.Inheritance;
import coil.data.InheritanceType;
import coil.util.Date;
import coil.util.UUID;

@Entity
@Inheritance(strategy = InheritanceType.TABLE_PER_CLASS)
@Getter @Setter
public abstract class Shape {
    @Id
    private UUID id = UUID.randomUUID();
    private String label;
    private Date drawn;

    abstract Double area();
}
