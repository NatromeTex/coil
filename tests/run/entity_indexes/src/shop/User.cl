module shop;

import coil.Getter;
import coil.Setter;
import coil.data.Column;
import coil.data.Embedded;
import coil.data.Entity;
import coil.data.GeneratedValue;
import coil.data.Id;
import coil.data.Index;
import coil.data.Table;
import coil.data.UniqueConstraint;

// Columns of an embedded object, and one with a name of its own.
@Entity
@Table(name = "users",
       uniqueConstraints = {@UniqueConstraint(name = "uk_users_home", columnNames = {"city", "street"}),
                            @UniqueConstraint(columnNames = "nick")},
       indexes = @Index(columnList = "street desc, nick", unique = true))
@Getter
@Setter
public class User {
    @Id
    @GeneratedValue
    private Int id;

    @Column(name = "nick", length = 50)
    private String displayName;

    @Embedded
    private Home home;
}
