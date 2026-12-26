module j;

import coil.Logger;
import coil.boot.Autowired;
import coil.boot.Component;
import coil.data.JdbcTemplate;
import coil.util.Date;
import coil.util.List;
import coil.util.Map;

@Component
@Logger
public class Demo {
    @Autowired
    private JdbcTemplate jdbc;
    @Autowired
    private Items items;

    public void run() {
        jdbc.execute("drop table if exists item");
        jdbc.execute("create table item (id bigint primary key, name varchar(50), price double precision, day date)");
        log.info("added {}", items.add(1, "pen", 1.5));
        items.add(2, "book", 12.0);
        items.add(3, null, null);
        log.info("{}", items.find(1));
        log.info("{}", items.find(3));
        log.info("{}", items.cheaperThan(20.0));
        log.info("updated {}", jdbc.update("update item set day = ? where id < ?", Date.of(2026, 12, 26), 3));

        log.info("count {}", jdbc.queryForObject("select count(*) from item", Int.class));
        log.info("name {}", jdbc.queryForObject("select name from item where id = ?", String.class, 2));
        log.info("day {}", jdbc.queryForObject("select day from item where id = ?", Date.class, 2));
        log.info("names {}", jdbc.queryForList("select name from item order by id", String.class));
        List<String> days = jdbc.query("select id, day from item order by id",
            (row, n) -> n + ":" + row.getInt(1) + ":" + row.getDate("day") + ":" + row.getObject("id"));
        log.info("days {}", days);
        for (Map<String, Object> row : jdbc.queryForList("select id, name from item where id > ? order by id", 1)) {
            log.info("row {} {}", row.get("id"), row.get("name"));
        }
        log.info("map {}", jdbc.queryForMap("select name from item where id = ?", 1).get("name"));

        List<Object> a = List.of(4, "a", 4.0);
        List<Object> b = List.of(5, "b", 5.0);
        List<List<Object>> batch = List.of(a, b);
        log.info("batch {}", jdbc.batchUpdate("insert into item (id, name, price) values (?, ?, ?)", batch));

        try {
            items.find(99);
        } catch (EmptyResultDataAccessException e) {
            log.info("{}", e.getMessage());
        }
        try {
            jdbc.queryForObject("select id from item", Int.class);
        } catch (IncorrectResultSizeDataAccessException e) {
            log.info("{}", e.getMessage());
        }
        try {
            items.addTwice(7);
        } catch (DataIntegrityViolationException e) {
            log.info("twice: {} left", jdbc.queryForObject("select count(*) from item where id = 7", Int.class));
        }
        try {
            jdbc.query("select id from item", (row, n) -> row.getString("nme"));
        } catch (InvalidDataAccessResourceUsageException e) {
            log.info("{}", e.getMessage());
        }
        try {
            jdbc.queryForObject("select name from item where id = 1", Int.class);
        } catch (DataIntegrityViolationException e) {
            log.info("{}", e.getMessage());
        }
        jdbc.execute("drop table item");
    }
}
