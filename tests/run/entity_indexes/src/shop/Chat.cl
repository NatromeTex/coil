module shop;

import coil.Getter;
import coil.Setter;
import coil.data.Entity;
import coil.data.GeneratedValue;
import coil.data.Id;
import coil.data.Index;
import coil.data.JoinColumn;
import coil.data.JoinTable;
import coil.data.ManyToMany;
import coil.data.ManyToOne;
import coil.data.Table;
import coil.data.UniqueConstraint;
import coil.util.DateTime;
import coil.util.List;

// Join columns.
@Entity
@Table(name = "chats",
       uniqueConstraints = @UniqueConstraint(columnNames = {"user_a_id", "user_b_id"}),
       indexes = {@Index(columnList = "created_at"),
                  @Index(name = "ix_chats_recent", columnList = "user_a_id, created_at DESC")})
@Getter
@Setter
public class Chat {
    @Id
    @GeneratedValue
    private Int id;

    @ManyToOne
    @JoinColumn(name = "user_a_id")
    private User userA;

    @ManyToOne
    @JoinColumn(name = "user_b_id")
    private User userB;

    private DateTime createdAt;

    // A List's join table has no key of its own.
    @ManyToMany
    @JoinTable(uniqueConstraints = @UniqueConstraint(columnNames = {"chat_id", "labels_id"}))
    private List<Label> labels;
}
