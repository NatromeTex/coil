module two;

import coil.data.Column;
import coil.data.Entity;
import coil.data.Id;
import coil.data.Table;
import coil.data.Transient;
import coil.util.Date;
import coil.util.DateTime;
import coil.util.Instant;
import coil.util.List;
import coil.util.UUID;

// Every column type, the naming rules, and an SQL keyword for a name.
@Entity(name = "Ignored")
@Table(name = OrderItem.TABLE)
public class OrderItem {
    static final String TABLE = "Order";

    @Id UUID id;
    @Column(nullable = false) String productName;
    @Column(unique = true) Int line1Number;
    Double price;
    Float weight;
    Boolean paid;
    Char size;
    Date dueOn;
    DateTime createdAt;
    Instant sentAt;
    String userID;
    @Transient List<String> notes;
}
