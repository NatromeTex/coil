entry g.Main;

import coil.util.Date;
import coil.util.DateTime;
import coil.util.Duration;
import coil.util.List;

public class Main {
    static void main() {
        Date a = new Date();
        Date b = "2026-12-05";
        Date c = Date.of(2026, 12);
        DateTime t = Date.now();
        Date d = Date.now().plusHours(1);
        Duration e = Duration.between(Date.now(), Date.now());
        Int f = Duration.ofDays(1);
        Duration.ZERO = Duration.ofDays(2);
        List<List<Int>> ds = new List<>();
        ds.sort();
    }
}
