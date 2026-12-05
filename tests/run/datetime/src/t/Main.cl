entry t.Main;

import coil.Logger;
import coil.util.Date;
import coil.util.DateTime;
import coil.util.Duration;
import coil.util.Instant;
import coil.util.List;
import coil.util.Map;

@Logger
public class Main {
    static void main() {
        // Date
        Date d = Date.of(2024, 1, 31);
        log.info("date {} y={} m={} d={} doy={} dow={} leap={} len={} epochDay={}", d, d.getYear(), d.getMonthValue(),
                 d.getDayOfMonth(), d.getDayOfYear(), d.getDayOfWeek(), d.isLeapYear(), d.lengthOfMonth(),
                 d.toEpochDay());
        log.info("plus: {} {} {} {} {}", d.plusDays(30), d.plusWeeks(2), d.plusMonths(1), d.plusMonths(13),
                 d.plusYears(1).plusMonths(1));
        log.info("minus: {} {} {}", d.minusDays(31), d.minusMonths(2), Date.of(2024, 2, 29).minusYears(1));
        Date p = Date.parse("2026-12-05");
        log.info("parse {} before={} after={} cmp={} eq={} hash={}", p, d.isBefore(p), d.isAfter(p), d.compareTo(p),
                 p.equals(Date.of(2026, 12, 5)), p.hashCode());
        log.info("years: {} {} {} {}", Date.of(-1, 3, 4), Date.of(12345, 1, 1), Date.of(1, 1, 1).minusDays(1),
                 Date.ofEpochDay(0));
        log.info("format: {} | {}", p.format("dd/MM/yyyy"), p.format("EEEE, MMMM d, yy 'w''k' D EEE MMM"));

        // DateTime
        DateTime t = DateTime.of(2026, 12, 5, 14, 3);
        log.info("dt {} {} {}", t, DateTime.of(2026, 12, 5, 14, 3, 7), DateTime.of(2026, 12, 5, 14, 3, 7, 120000000));
        log.info("nanos: {} {}", DateTime.of(2026, 1, 1, 0, 0, 0, 120000), DateTime.of(2026, 1, 1, 0, 0, 0, 1));
        log.info("getters: {} {} {} {} {}", t.getHour(), t.getMinute(), t.getSecond(), t.getNano(), t.getDayOfWeek());
        log.info("plus: {} {} {} {}", t.plusHours(10), t.plusMinutes(-5000), t.plusSeconds(86400 * 400),
                 t.minusNanos(1));
        log.info("months: {} toDate={} atTime={}", DateTime.of(2024, 3, 31, 23, 59).minusMonths(1), t.toDate(),
                 p.atTime(9, 30));
        DateTime pt = DateTime.parse("2026-12-05T14:03:07.5");
        log.info("parse {} cmp={} hash={} start={}", pt, pt.compareTo(t), pt.hashCode(), p.atStartOfDay());
        log.info("format: {} | {}", pt.format("yyyy-MM-dd HH:mm:ss"), pt.format("h:mm a, SSS k K"));

        // Instant
        Instant i = Instant.ofEpochMilli(1733407387123);
        log.info("instant {} ms={} sec={} nano={} hash={}", i, i.toEpochMilli(), i.getEpochSecond(), i.getNano(),
                 i.hashCode());
        log.info("instants: {} {} {} {}", Instant.EPOCH, Instant.ofEpochSecond(-1), Instant.ofEpochMilli(-1),
                 Instant.ofEpochMilli(-1).toEpochMilli());
        Instant j = Instant.parse("2024-12-05T14:03:07.123Z");
        log.info("parse {} eq={} plus={} minus={}", j, j.equals(i), j.plusMillis(877), j.minus(Duration.ofDays(1)));

        // Duration
        Duration du = Duration.ofSeconds(29172, 345000000);
        log.info("duration {} {} {} {} {}", du, Duration.ofMillis(-500), Duration.ofDays(1), Duration.ZERO,
                 Duration.ofSeconds(-90));
        log.info("to: {} {} {} {} {}", du.toHours(), du.toMinutes(), du.toMillis(), Duration.ofMillis(-1500).toMillis(),
                 du.toNanos());
        log.info("ops: {} {} {} {} {}", du.plus(Duration.ofMinutes(1)), du.minus(Duration.ofHours(9)),
                 du.multipliedBy(3), du.negated(), du.negated().abs());
        log.info("between: {} {}", Duration.between(Instant.EPOCH, i),
                 Duration.between(t, DateTime.of(2026, 12, 4, 10, 0)));
        log.info("cmp={} zero={} neg={} hash={}", du.compareTo(Duration.ofHours(8)), Duration.ZERO.isZero(),
                 Duration.ofMillis(-1).isNegative(), du.hashCode());

        // In collections: sort and map keys
        List<Date> dates = List.of(Date.of(2025, 5, 1), Date.of(2024, 12, 31), Date.of(2025, 1, 15));
        dates.sort();
        Map<Date, String> events = new Map<>();
        events.put(Date.of(2026, 12, 25), "xmas");
        log.info("sorted {} lookup={}", dates, events.get(Date.parse("2026-12-25")));

        // now(): only the shape is stable
        log.info("now: {} {} {}", Date.now().toString().length(), DateTime.now().getYear() > 2000,
                 Instant.now().isAfter(Instant.parse("2020-01-01T00:00:00Z")));
    }
}
