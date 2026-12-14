module p;

import coil.data.Entity;
import coil.data.Id;

@Entity
public class Account {
    @Id
    Int id;
    Int balance;

    Account() {}

    Account(Int id, Int balance) {
        this.id = id;
        this.balance = balance;
    }
}
