entry b.Main;

import coil.Logger;
import coil.util.List;
import coil.util.Math;
import coil.util.Objects;
import coil.util.Random;
import coil.util.Set;
import coil.util.UUID;

class Point {
    Int x;
    Int y;

    Point(Int x, Int y) {
        this.x = x;
        this.y = y;
    }

    public Boolean equals(Point o) { return o != null && x == o.x && y == o.y; }
    public Int hashCode() { return Objects.hash(x, y); }
    public String toString() { return String.format("(%d, %d)", x, y); }
}

@Logger
public class Main {
    static void main() {
        // String methods
        String s = "  Hello, Coil!  ";
        String t = s.trim();
        log.info("[{}] len={} charAt(1)={} sub={} sub2={}", t, t.length(), t.charAt(1), t.substring(7),
                 t.substring(0, 5));
        log.info("indexOf: {} {} {} {} last: {} {}", t.indexOf("l"), t.indexOf('o'), t.indexOf("l", 4),
                 t.indexOf("zz"), t.lastIndexOf("l"), t.lastIndexOf('o'));
        log.info("contains={} starts={} ends={}", t.contains("Coil"), t.startsWith("Hell"), t.endsWith("!"));
        log.info("upper={} lower={} strip=[{}]", t.toUpperCase(), t.toLowerCase(), "\t x \n".strip());
        log.info("empty={} {} blank={} {}", "".isEmpty(), " ".isEmpty(), " \t".isBlank(), "a".isBlank());
        log.info("replace: {} {} {}", t.replace("l", "L"), t.replace('o', '0'), "ab".replace("", "-"));
        log.info("repeat: {}", "ab".repeat(3));
        log.info("split: {} {} {} {}", "a,b,,c,,".split(","), "".split(","), "abc".split(""), "a--b".split("--"));
        log.info("equals: {} {} {} ignoreCase: {}", t.equals("Hello, Coil!"), t.equals(null), t.equals("x"),
                 "COIL".equalsIgnoreCase("coil"));
        log.info("compareTo: {} {} {} {}", "apple".compareTo("banana"), "b".compareTo("a"), "ab".compareTo("abc"),
                 "same".compareTo("same"));
        log.info("hashCode: {} {} {}", "coil".hashCode(), "".hashCode(), "héllo".hashCode());
        log.info("unicode: len={} charAt={} upper={} sub={}", "héllo wörld".length(), "héllo".charAt(1),
                 "straße ΣΊΣΥΦΟΣ".toUpperCase(), "héllo".substring(1, 3));
        log.info("chained: {}", "  a-b-c  ".trim().toUpperCase().replace("-", "+").split("+").size());

        // String statics
        log.info("join: {} | {} | {}", String.join(", ", "a", "b", "c"), String.join("-", List.of("x", "y")),
                 String.join("/", Set.of("p", "q")));
        log.info("valueOf: {} {} {} {}", String.valueOf(42), String.valueOf(2.5), String.valueOf(true),
                 String.valueOf('c'));
        log.info("format: {}", String.format("%s is %d years, %.2f m, %5s|%-5s|%05d|%x|%c|%b|%%|%,d",
                 "Ann", 31, 1.756, "r", "l", 42, 255, 'z', true, 1234567));
        log.info("format floats: {} {} {} {}", String.format("%.1f", 0.25), String.format("%.2f", 1.005),
                 String.format("%e", 12345.678), String.format("%.0f", 2.5));
        log.info("format misc: {}", String.format("%s %s %S %+d %08.3f %1$s", null, new Point(1, 2), "up", 5, -3.14159));

        // Parsing and builtin methods
        log.info("parse: {} {} {} {} {}", Int.parseInt("-42"), Double.parseDouble(" 1e3 "), Float.parseFloat("2.5f"),
                 Boolean.parseBoolean("TRUE"), Boolean.parseBoolean(null));
        Int n = 7;
        Double d = 0.1 + 0.2;
        log.info("Int: {} {} {} {} max={} min={}", n.compareTo(9), n.equals(7), n.hashCode(), n.toString(),
                 Int.MAX_VALUE, Int.MIN_VALUE);
        log.info("Double: {} {} {} nan={} inf={} hash={}", d, d.compareTo(0.3), Double.compare(0.0, -0.0),
                 Double.NaN.isNaN(), Double.POSITIVE_INFINITY.isInfinite(), (1.5).hashCode());
        log.info("Boolean: {} {}", true.compareTo(false), false.hashCode());
        log.info("Char: {} {} {} {} {} {} {}", Char.isDigit('7'), Char.isLetter('é'), Char.isWhitespace(' '),
                 Char.isUpperCase('Q'), Char.toUpperCase('ä'), Char.toLowerCase('Ω'), 'a'.compareTo('c'));

        // Math
        log.info("abs: {} {} {}", Math.abs(-5), Math.abs(-2.5), Math.abs(Int.MIN_VALUE));
        log.info("min/max: {} {} {} {}", Math.min(3, 8), Math.max(3, 8), Math.min(1, 2.5), Math.max(-0.0, 0.0));
        log.info("pow={} sqrt={} floor={} ceil={} round: {} {} {}", Math.pow(2, 10), Math.sqrt(2), Math.floor(-1.5),
                 Math.ceil(1.2), Math.round(2.5), Math.round(-2.5), Math.round(0.49999999999999994));
        log.info("PI={} E={}", Math.PI, Math.E);

        // Objects
        Point p = new Point(1, 2);
        Point q = new Point(1, 2);
        Point none = null;
        log.info("Objects.equals: {} {} {} {}", Objects.equals(p, q), Objects.equals(none, none),
                 Objects.equals(p, none), Objects.equals("a", "a"));
        log.info("Objects.hash: {} {} {}", Objects.hash(1, "a", null), p.hashCode(), Objects.hashCode(none));
        log.info("isNull: {} {} toString: {} {}", Objects.isNull(none), Objects.nonNull(p), Objects.toString(p),
                 Objects.toString(none, "n/a"));
        log.info("requireNonNull: {}", Objects.requireNonNull(p, "p"));
        Set<Point> pts = new Set<>();
        pts.add(p);
        pts.add(q);
        log.info("points: {}", pts);

        // Random: seeded output matches java.util.Random
        Random r = new Random(42);
        log.info("random: {} {} {} {} {}", r.nextInt(), r.nextInt(100), r.nextInt(10, 20), r.nextDouble(),
                 r.nextBoolean());
        Random r2 = new Random(42);
        log.info("same seed: {}", r2.nextInt());
        Random free = new Random();
        Int roll = free.nextInt(6);
        log.info("roll in range: {}", roll >= 0 && roll < 6);

        // UUID
        UUID id = UUID.fromString("123e4567-e89b-12d3-a456-426614174000");
        log.info("uuid: {} hash={} eq={} cmp={}", id, id.hashCode(),
                 id.equals(UUID.fromString("123E4567-E89B-12D3-A456-426614174000")),
                 id.compareTo(UUID.fromString("ffffffff-0000-0000-0000-000000000000")));
        String rnd = UUID.randomUUID().toString();
        log.info("random uuid: len={} version={}", rnd.length(), rnd.charAt(14));
    }
}
