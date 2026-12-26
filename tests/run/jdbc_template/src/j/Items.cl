module j;

import coil.boot.Repository;
import coil.data.JdbcTemplate;
import coil.data.RowMapper;
import coil.data.Transactional;
import coil.util.List;

// The template by constructor injection.
@Repository
public class Items {
    private final JdbcTemplate jdbc;
    private final RowMapper<Item> mapper = (row, n) -> new Item(row.getInt("id"), row.getString("name"), row.getDouble("price"));

    public Items(JdbcTemplate jdbc) {
        this.jdbc = jdbc;
    }

    public Int add(Int id, String name, Double price) {
        return jdbc.update("insert into item (id, name, price) values (?, ?, ?)", id, name, price);
    }

    public Item find(Int id) {
        return jdbc.queryForObject("select * from item where id = ?", mapper, id);
    }

    public List<Item> cheaperThan(Double price) {
        return jdbc.query("select * from item where price < ? order by id", mapper, price);
    }

    @Transactional
    public void addTwice(Int id) {
        add(id, "first", 1.0);
        add(id, "again", 1.0);
    }
}
