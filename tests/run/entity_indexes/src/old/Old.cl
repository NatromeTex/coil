module old;

import coil.boot.Autowired;
import coil.boot.Component;
import coil.boot.PostConstruct;
import coil.boot.Value;
import coil.data.JdbcTemplate;
import coil.util.List;

@Component
public class Old {
    @Autowired
    private JdbcTemplate jdbc;
    @Value("${step}")
    private String step;

    @PostConstruct
    void run() {
        if (step.equals("repair")) {
            jdbc.update("delete from account where id = ?", 2);
            return;
        }
        // run.sh also runs this on PostgreSQL and MySQL
        for (String table : List.of("chats_labels", "chats", "label", "users", "photo", "note", "shape", "account")) {
            jdbc.execute("drop table if exists " + table);
        }
        if (step.equals("drop")) return;
        jdbc.execute("create table account (id bigint primary key, tenant varchar(50), email varchar(100))");
        jdbc.update("insert into account values (1, 'a', 'x@y'), (2, 'a', 'x@y')");
    }
}
