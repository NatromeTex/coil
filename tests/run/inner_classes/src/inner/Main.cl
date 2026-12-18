entry inner.Main;

import coil.util.List;
import coil.util.Map;
import coil.util.Optional;
import coil.util.function.Supplier;

import coil.Logger;

@Logger
public class Main {
    public static void main() {
        // Fields and methods of the outer object, and Outer.this.
        Counter c = new Counter("clicks");
        Counter.Step one = c.new Step(1);
        Counter.Step ten = c.new Step(10);
        one.apply();
        ten.apply();
        one.apply();
        log.info("{} {}", c.describe(), one.owner());

        // Created inside the outer class, kept in its fields.
        Counter d = new Counter("taps");
        d.addTwice();
        log.info("{}", d.describe());

        // Copies of the outer object take the inner objects in their fields with them.
        Counter e = d;
        e.addTwice();
        log.info("{} / {}", d.describe(), e.describe());
        Counter f = Counter.make("made");
        f.addTwice();
        log.info("{}", f.describe());

        // An inner object in a list of the outer object.
        Playlist p = new Playlist();
        p.add("intro");
        p.add("verse");
        Playlist q = p;
        q.add("outro");
        log.info("{} | {}", p.describeAll(), q.describeAll());
        log.info("{} | {}", p.describeKept(), q.describeKept());

        // An iterator, as an inner class.
        Range r = new Range(3, 6);
        Cursor it = r.iterator();
        List<Int> seen = new List<>();
        while (it.hasNext()) {
            seen.add(it.take());
        }
        log.info("{}", seen);

        // Inner classes inside inner classes, and anonymous classes inside them.
        Building b = new Building("north");
        Building.Floor floor = b.new Floor(2);
        Building.Floor.Room room = floor.new Room("201");
        log.info("{}", room.address());
        Supplier<String> s = room.labeller();
        log.info("{}", s.get());

        // Inheritance between inner classes.
        Zoo z = new Zoo("city");
        Zoo.Animal a = z.new Lion();
        log.info("{} {}", a.describe(), z.count);

        // Lambdas in inner classes, and inner objects created in lambdas.
        Counter g = new Counter("lambdas");
        g.viaLambda();
        log.info("{}", g.describe());

        // Private members both ways.
        Vault v = new Vault();
        log.info("{}", v.peek());
    }
}

@Logger
class Counter {
    private String name;
    Int total = 0;
    Step auto = new Step(100);

    Counter(String name) {
        this.name = name;
    }

    static Counter make(String name) {
        Counter c = new Counter(name);
        return c;
    }

    void addTwice() {
        auto.apply();
        auto.apply();
    }

    String describe() {
        return name + "=" + total;
    }

    void viaLambda() {
        Supplier<Step> make = () -> new Step(1000);
        Step s = make.get();
        s.apply();
        Supplier<Int> twice = s.doubler();
        log.info("{}", twice.get());
    }

    class Step {
        Int by;

        Step(Int by) {
            this.by = by;
        }

        void apply() {
            total = total + by;
            Counter.this.total = Counter.this.total + 0;
        }

        String owner() {
            return name + " by " + by;
        }

        Supplier<Int> doubler() {
            return () -> total * 2;
        }
    }
}

class Playlist {
    List<Track> tracks = new List<>();
    Map<String, Track> byName = new Map<>();
    Optional<Track> first = Optional.empty();
    String title = "mix";

    Playlist add(String name) {
        Track t = new Track(name, tracks.size() + 1);
        tracks.add(t);
        byName.put(name, t);
        if (first.isEmpty()) {
            first = Optional.of(t);
        }
        return this;
    }

    String describeKept() {
        return byName.get("verse").describe() + " " + first.get().describe();
    }

    String describeAll() {
        String out = "";
        for (Track t : tracks) {
            out = out + t.describe() + " ";
        }
        return out.trim();
    }

    class Track {
        String name;
        Int number;

        Track(String name, Int number) {
            this.name = name;
            this.number = number;
        }

        String describe() {
            return title + "#" + number + ":" + name + "/" + tracks.size();
        }
    }
}

interface Cursor {
    Boolean hasNext();

    Int take();
}

class Range {
    Int from;
    Int to;

    Range(Int from, Int to) {
        this.from = from;
        this.to = to;
    }

    Cursor iterator() {
        return new Walker();
    }

    class Walker implements Cursor {
        Int next = from;

        public Boolean hasNext() {
            return next < to;
        }

        public Int take() {
            Int n = next;
            next = next + 1;
            return n;
        }
    }
}

class Building {
    String name;

    Building(String name) {
        this.name = name;
    }

    class Floor {
        Int level;

        Floor(Int level) {
            this.level = level;
        }

        class Room {
            String number;

            Room(String number) {
                this.number = number;
            }

            String address() {
                return name + " floor " + level + " room " + number + " (" + Building.this.name + ")";
            }

            Supplier<String> labeller() {
                return new Supplier<String>() {
                    public String get() {
                        return "label " + name + "/" + level + "/" + number;
                    }
                };
            }
        }
    }
}

class Zoo {
    String city;
    Int count = 0;

    Zoo(String city) {
        this.city = city;
    }

    abstract class Animal {
        Animal() {
            count = count + 1;
        }

        abstract String sound();

        String describe() {
            return sound() + " in " + city;
        }
    }

    class Lion extends Animal {
        String sound() {
            return "roar";
        }
    }
}

class Vault {
    private Int secret = 42;

    Int peek() {
        Key k = new Key();
        return k.open() + k.extra;
    }

    class Key {
        private Int extra = 1;

        Int open() {
            return secret;
        }
    }
}
