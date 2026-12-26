module z;

import coil.Getter;
import coil.Setter;
import coil.data.Entity;
import coil.data.GeneratedValue;
import coil.data.Id;
import coil.data.Inheritance;
import coil.data.InheritanceType;

@Entity
@Inheritance(strategy = InheritanceType.JOINED)
@Getter @Setter
public class Payment {
    @Id @GeneratedValue
    private Int id;
    private Double amount;

    public String how() { return "somehow"; }
}
