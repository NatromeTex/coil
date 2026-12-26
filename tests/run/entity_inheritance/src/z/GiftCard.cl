module z;

import coil.Getter;
import coil.Setter;
import coil.data.Entity;

@Entity
@Getter @Setter
public class GiftCard extends CardPayment {
    private String giver;

    @Override
    public String how() { return "gift of " + giver + ", " + getNumber(); }
}
