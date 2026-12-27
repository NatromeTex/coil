entry e.Main;

import coil.boot.Application;
import coil.boot.CoilApplication;
import coil.data.Column;
import coil.data.Embeddable;
import coil.data.Entity;
import coil.data.Id;
import coil.data.Index;
import coil.data.Inheritance;
import coil.data.InheritanceType;
import coil.data.JoinColumn;
import coil.data.JoinTable;
import coil.data.ManyToMany;
import coil.data.ManyToOne;
import coil.data.Table;
import coil.data.UniqueConstraint;
import coil.util.List;

@Application
class Main { static void main() { CoilApplication.run(Main.class); } }

@Embeddable class Place { String townName; String street; }

@Entity class User { @Id Int id; }

// Columns that the table doesn't have; a field's name suggests its column.
@Entity
@Table(name = "chats",
       uniqueConstraints = {@UniqueConstraint(columnNames = {"createdAt"}),
                            @UniqueConstraint(columnNames = {"userA"}),
                            @UniqueConstraint(columnNames = {"place"}),
                            @UniqueConstraint(columnNames = "nothing")},
       indexes = @Index(columnList = "place.townName"))
class Chat {
    @Id Int id;
    Int createdAt;
    @ManyToOne @JoinColumn(name = "user_a_id") User userA;
    Place place;
}

// Empty and repeated columns, and directions.
@Entity
@Table(uniqueConstraints = {@UniqueConstraint(columnNames = {}),
                            @UniqueConstraint(columnNames = {"a", "A"}),
                            @UniqueConstraint},
       indexes = {@Index(columnList = ""),
                  @Index(columnList = "a,,b"),
                  @Index(columnList = "a DOWN"),
                  @Index(columnList = "a desc b"),
                  @Index(columnList = "a, a desc"),
                  @Index(name = "no_columns")})
class Lists { @Id Int id; Int a; Int b; }

// Names, also of other tables' and of join tables'.
@Entity
@Table(indexes = {@Index(name = "ix_a", columnList = "a"),
                  @Index(name = "IX_A", columnList = "b"),
                  @Index(name = "chats", columnList = "a, b"),
                  @Index(name = "a_name_that_is_longer_than_the_sixty_four_characters_that_a_database_takes", columnList = "a")})
class Names { @Id Int id; Int a; Int b; }

@Entity
@Table(uniqueConstraints = @UniqueConstraint(name = "ix_a", columnNames = "id"))
class Again {
    @Id Int id;
    @ManyToMany @JoinTable(uniqueConstraints = {@UniqueConstraint(columnNames = {"again_id", "users"}),
                                                @UniqueConstraint(name = "ix_a", columnNames = "users_id")})
    List<User> users;
}

// Arguments of the wrong kind.
@Entity
@Table(uniqueConstraints = @Index(columnList = "id"),
       indexes = {"id", @Index(columns = "id"), @Index(columnList = "id", unique = 1)})
class Kinds { @Id Int id; }

@Entity @Inheritance(strategy = InheritanceType.JOINED) class Note { @Id Int id; Int room; }

@Entity
@Table(uniqueConstraints = @UniqueConstraint(columnNames = {"room", "url"}))
class Photo extends Note { String url; }

@Entity @Inheritance(strategy = InheritanceType.TABLE_PER_CLASS)
@Table(indexes = @Index(columnList = "id"))
abstract class Shape { @Id Int id; }

@Index(columnList = "id") @UniqueConstraint(columnNames = "id") class Lost {
    @Index(columnList = "x") Int x;
}
