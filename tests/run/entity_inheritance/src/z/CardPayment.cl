module z;

import coil.Getter;
import coil.Setter;
import coil.data.Entity;
import coil.data.ManyToOne;
import coil.data.Table;

@Entity
@Table(name = "cards")
@Getter @Setter
public class CardPayment extends Payment {
    private String number;
    @ManyToOne
    private Keeper owner;

    @Override
    public String how() { return "card " + number; }
}
