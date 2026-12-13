module shop.data;

import coil.data.Entity;
import coil.data.Id;
import coil.util.Date;
import coil.util.UUID;

@Entity
public class Receipt {
    @Id
    public UUID id;
    public Date paid;

    public Receipt() {}

    public Receipt(UUID id, Date paid) {
        this.id = id;
        this.paid = paid;
    }
}
