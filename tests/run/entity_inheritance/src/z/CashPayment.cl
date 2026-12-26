module z;

import coil.Getter;
import coil.Setter;
import coil.data.Entity;

@Entity
@Getter @Setter
public class CashPayment extends Payment {
    private Boolean coins;

    @Override
    public String how() { return "cash"; }
}
