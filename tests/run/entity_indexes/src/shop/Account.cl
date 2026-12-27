module shop;

import coil.Getter;
import coil.Setter;
import coil.data.Entity;
import coil.data.Id;
import coil.data.Table;
import coil.data.UniqueConstraint;

// An inherited column.
@Entity
@Table(name = "account", uniqueConstraints = @UniqueConstraint(columnNames = {"tenant", "email"}))
@Getter
@Setter
public class Account extends Tenanted {
    @Id
    private Int id;
    private String email;
}
