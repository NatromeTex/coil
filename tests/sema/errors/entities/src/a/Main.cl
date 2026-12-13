entry a.Main;

import coil.boot.Application;
import coil.boot.Component;
import coil.data.Column;
import coil.data.Entity;
import coil.data.GeneratedValue;
import coil.data.Id;
import coil.data.Table;
import coil.data.Transient;
import coil.util.List;

@Application
public class Main {
    @Id Int notAnEntity;

    static void main() {}

    @Column void method() {}
}

@Table(name = "x")
class OnlyTable {}

@Entity
class NoId {
    String name;
}

@Entity
class TwoIds {
    @Id Int a;
    @Id Int b;
}

@Entity
interface Iface {}

@Entity
class Generic<T> {
    @Id Int id;
}

@Entity
@Component
class Both {
    @Id Int id;
}

class Base {}

@Entity
class Derived extends Base {
    @Id Int id;
}

@Entity
class NeedsArgs {
    @Id Int id;
    NeedsArgs(Int id) { this.id = id; }
}

@Entity
class Types {
    @Id(1) Int id;
    List<String> tags;
    Base base;
    @Transient List<String> fine;
}

@Entity
class Generated {
    @Id @GeneratedValue String id;
    @GeneratedValue Int other;
}

@Entity
class Strategy {
    @Id @GeneratedValue(strategy = GenerationType.IDENTITY) Int id;
}

@Entity
class Columns {
    @Id @Transient Int id;
    @Column(length = 0) String a;
    @Column(length = "x") String b;
    @Column(nullable = 1) String c;
    @Column(name = "firstName") String d;
    String firstName;
    @Column("positional") String e;
    @Column @Column String f;
}

@Entity
@Table(name = "shared")
class FirstShared {
    @Id Int id;
}

@Entity
class Shared {
    @Id Int id;
}

@Entity(name = 1)
@Entity
@Id
class Args {
    @Entity @Id Int id;
}
