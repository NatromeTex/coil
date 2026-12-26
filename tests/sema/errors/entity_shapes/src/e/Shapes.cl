entry e.App;

import coil.boot.Application;
import coil.boot.CoilApplication;
import coil.data.AttributeOverride;
import coil.data.AttributeOverrides;
import coil.data.Column;
import coil.data.DiscriminatorColumn;
import coil.data.DiscriminatorValue;
import coil.data.Embeddable;
import coil.data.Embedded;
import coil.data.Entity;
import coil.data.GeneratedValue;
import coil.data.Id;
import coil.data.Inheritance;
import coil.data.InheritanceType;
import coil.data.JdbcTypeCode;
import coil.data.JpaRepository;
import coil.data.ManyToMany;
import coil.data.ManyToOne;
import coil.data.MappedSuperclass;
import coil.data.SqlTypes;
import coil.data.Table;
import coil.util.List;
import coil.util.Optional;

@Embeddable
public class Shapes {
    String city;
    @Id Int id;
    @ManyToOne Plain plain;
}

@Embeddable class NoCtor { NoCtor(Int x) {} String a; }
@Embeddable("x") abstract class Abstract { String a; }
@Embeddable @Entity class Both { @Id Int id; }
@Inheritance class NotEntity { @Embedded Shapes s; }

@Embeddable class Place { String city; String street; }

@Entity
class Plain {
    @Id Int id;
    @Embedded String wrong;
    @Embedded @Column(name = "x") Place columned;
    Place other;
    @AttributeOverride(name = "town", column = @Column(name = "t"))
    @AttributeOverride(name = "city", column = @Column(name = "a_city"))
    @AttributeOverride(name = "city") @AttributeOverrides(1)
    Place third;
    @JdbcTypeCode List<String> noType;
    @JdbcTypeCode(SqlTypes.VARCHAR) List<String> badType;
    @JdbcTypeCode(SqlTypes.JSON) Optional<String> notJson;
    @JdbcTypeCode(SqlTypes.JSON) List<String> tags;
    List<String> plainList;
}

@Entity
class KeyIsPlace {
    @Id Place id;
}

@MappedSuperclass
class Base {
    @Id @GeneratedValue Int id;
    @ManyToMany List<Plain> plains;
}

@Entity
@Inheritance(strategy = InheritanceType.JOINED)
@DiscriminatorColumn(name = "kind")
class Root extends Base {
    String name;
}
@Entity @Inheritance @DiscriminatorValue class Leaf extends Root { @Id Int again; String dtype; }
@Entity @DiscriminatorValue("Leaf") class Twin extends Root { @Column(name = "name") String title; Int size; }
@Entity class Other extends Root { String size; }

@Entity
class Single { @Id Int id; }
@Entity @Table(name = "mine") class SingleSub extends Single {}

@Entity
@Inheritance(strategy = InheritanceType.TABLE_PER_CLASS)
class PerClass { @Id @GeneratedValue Int id; }
@Entity @Inheritance(strategy = InheritanceType.SOME) class Strange { @Id Int id; }
@Entity class Loop { @Id Int id; }
@Entity class LoopSub extends Loop { @ManyToOne Loop next; }

interface Plains extends JpaRepository<Plain, Int> {
    List<Plain> findByTags(String t);
    List<Plain> findByOtherTown(String t);
    List<Plain> findByTagsIsNotNullAndOtherCity(Int c);
}

@Application
class App {
    static void main() { CoilApplication.run(App.class); }
}
