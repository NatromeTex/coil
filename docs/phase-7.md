# Phase 7 — `coil.data`: Databases, JDBC & Repositories

**Status: 7a complete (2026-12-08); 7b–7d planned.**

**Goal.** Coil services keep their data in SQLite, PostgreSQL or MySQL the way Spring
Boot services do: a configured `DataSource`, `JdbcTemplate`, then Spring Data style
entities and repositories. After that, the user's own Spring Boot toy apps are ported to
Coil as real-world tests.

**Ground rules.** As in Phases 3–5: undecided questions follow Spring Boot (and Java for
language questions). Recorded Coil decisions override that and are listed at the end.

| Step | What |
| --- | --- |
| 7a | Drivers: one connection API over SQLite, PostgreSQL and MySQL (`java.sql`'s role) |
| 7b | `coil.datasource.*` configuration, `DataSource`, `JdbcTemplate`, `schema.sql`/`data.sql`, `@Transactional` |
| 7c | Entities and repositories (`@Entity`, `@Id`, `CrudRepository<T, ID>`, derived queries) |
| 7d | JSON ↔ table mapping |

7b onwards needs language features that Phase 6 must deliver first: interfaces (repository
types), user generics (`Repository<T, ID>`), lambdas (`RowMapper`), and `Object` or an
equivalent for untyped rows (`queryForList`).

## 7a. Drivers

**Decisions (2026-12-07).**
- **No client libraries.** The PostgreSQL and MySQL clients speak the wire protocol
  themselves, so Coil programs link nothing extra on Linux, macOS or Windows. The
  authentication hashing is in the runtime too.
- **SQLite is vendored**: the 3.55.0 amalgamation in `runtime/vendor/sqlite3`, compiled
  once and cached.
- **No H2.** The in-memory test database is SQLite's `jdbc:sqlite::memory:`.
- **No TLS yet.** PostgreSQL connections never ask for SSL. MySQL's
  `caching_sha2_password` full authentication uses the server's RSA key instead.

| Feature | Behaviour |
| --- | --- |
| URLs | JDBC's: `jdbc:sqlite:app.db`, `jdbc:sqlite::memory:`, `jdbc:sqlite:file:x?mode=memory&cache=shared`, `jdbc:postgresql://host[:port][/db][?k=v&...]`, `jdbc:mysql://host[:port][/db][?k=v&...]`. `jdbc:` is optional. `[::1]` hosts work. Query parameters are properties (`user`, `password`, `connectTimeout`, ...). Explicit credentials win over them. An unknown scheme gives `08001 No suitable driver found for ...`. |
| `DriverManager::getConnection(url, user, password)` | Returns a `Connection`: `execute(sql, params)`, `begin`/`commit`/`rollback`, `in_transaction`, `is_valid`, `close`, `is_closed`, `product_name`/`product_version`. Auto-commit is on until `begin()`. |
| Parameters | JDBC's `?` on every driver. The scanner skips string literals, quoted identifiers, `--`/`/* */` comments, PostgreSQL `$tag$` strings, and MySQL `#` comments and backslash escapes. A count mismatch gives `07001 The statement has 1 parameter but 0 were given`. |
| Values | `SqlValue`: null, Int (64-bit), Double, Bool, Text, Bytes. Getters convert as JDBC's do (`getLong` on `'42'`, pgjdbc's boolean spellings). A failed conversion gives `22018`. |
| Results | Read in full, as pgjdbc and Connector/J do by default. Columns carry the label (`AS`) and the database's type name (`int4`, `VARCHAR`, `INTEGER`). `find_column` is case-insensitive. `update_count` is `-1` for a query. `generated_key` is SQLite's `last_insert_rowid` and MySQL's `LAST_INSERT_ID`; PostgreSQL uses `RETURNING`. |
| Errors | `SQLException` (a `Panic`): message, SQLState and vendor code. PostgreSQL's text follows pgjdbc (`ERROR: ...` with `Detail:`/`Hint:`/`Position:` lines). MySQL's is the server message and error number. SQLite's is sqlite-jdbc's `[SQLITE_CONSTRAINT_UNIQUE] ...`, with class 23 SQLStates added for constraint failures. An I/O failure closes the connection (`08006` / `08S01`). Use after `close` gives `08003`. |
| SQLite | sqlite-jdbc's defaults: busy timeout 3 s, foreign keys off, one private database per `:memory:` connection. Several statements in one call run in order and return the last result. |
| PostgreSQL | Protocol 3.0. Authentication: trust, cleartext, MD5 and SCRAM-SHA-256. Session: `client_encoding=UTF8`, `DateStyle=ISO`, `TimeZone=UTC`, `extra_float_digits=3`, `application_name=Coil` (or `ApplicationName`). With parameters it uses the extended protocol on the unnamed statement, sending pgjdbc's types (`int8`, `float8`, `bool`, `varchar` or unspecified with `stringtype=unspecified`, `bytea`). Without parameters it uses the simple protocol, so scripts work. Results are text, converted by type OID. An error inside a transaction aborts it until rollback (`25P02`), as in PostgreSQL. `connectTimeout` is in seconds (default 10). |
| MySQL | Handshake v10 and protocol 4.1, with Connector/J's defaults. `mysql_native_password` and `caching_sha2_password`; full authentication needs `allowPublicKeyRetrieval=true` or `serverRSAPublicKeyFile`, otherwise `Public Key Retrieval is not allowed`. Statements are `COM_QUERY` text with parameters escaped in (`useServerPrepStmts=false`), honouring `NO_BACKSLASH_ESCAPES`. Update counts are rows matched (`CLIENT_FOUND_ROWS`). `TINYINT(1)` reads as a boolean (`tinyInt1isBit`). One statement per call (`allowMultiQueries=false`). Packets over 16 MB are split and joined. `connectTimeout` is in ms (default: the system's). |

**As built.**
- `runtime/include/coil/net/socket.hpp`: the portable socket layer, moved out of
  `web.hpp` (which aliases it), plus client `connect(host, port, timeout)` and a blocking
  `Stream`.
- `runtime/include/coil/data/`: `driver.hpp` (API, URLs, placeholders), `crypto.hpp`
  (MD5, SHA-1, SHA-256, HMAC, PBKDF2, base64, RSA-OAEP), `sqlite.hpp`, `postgres.hpp`,
  `mysql.hpp`, `data.hpp` (`DriverManager`). Header-only, apart from `sqlite3.o`.
- `runtime/vendor/sqlite3/`: the amalgamation, its version and hash in `README.md`.
  Compiled with `-DSQLITE_OMIT_LOAD_EXTENSION -DSQLITE_THREADSAFE=1`.
- Nothing in the compiler yet. Coil code reaches the drivers from 7b on. The
  driver will then link `sqlite3.o` into programs that use `coil.data`, from a cache
  so it compiles once.

**Tests.**

| Test | Covers |
| --- | --- |
| `tests/data/unit_test.cpp` | Hash vectors (RFC 1321, FIPS 180, RFC 4231, RFC 7914), the RFC 7677 SCRAM exchange, base64, URL parsing, placeholder scanning, value conversions |
| `tests/data/driver_test.cpp <url>` | The same checks on every backend: DDL, every parameter kind, escaping and UTF-8, nulls, blobs, labels, update counts (matched rows), generated keys, commit/rollback, SQLStates for syntax/unique/not-null/missing-table errors, recovery after errors, aborted transactions, a 17 MB value, multi-statement scripts, close, bad password, refused connection |

`tests/run.sh` builds `build/data/sqlite3.o` once and runs the suite on SQLite (in memory
and file) every time. It runs on PostgreSQL and MySQL when they listen on
127.0.0.1:5432 / 3306 and prints `SKIP` otherwise. `COIL_TEST_PG_URL` and
`COIL_TEST_MYSQL_URL` override the URLs. `wsl -u root bash tests/data/setup-servers.sh`
starts both servers and creates database `coil_test` with user `coil` / `coil` (MySQL
with `caching_sha2_password`). The suite also passes under ASan/UBSan. It was checked
against PostgreSQL 16 and MySQL 8.0.46 (Ubuntu 24.04). The RSA path was checked by
restarting MySQL, which empties its authentication cache.

**Not yet:** TLS, PostgreSQL MD5 against a live server (only its hashing is tested),
`COPY`, `LISTEN/NOTIFY`, cancel requests, cursors and streaming results, server-side
prepared statement caching, MySQL `LOAD DATA LOCAL`, connection pooling (7b).

## 7b. DataSource and JdbcTemplate (planned)

| Feature | Spring behaviour, as it applies to Coil |
| --- | --- |
| Configuration | `[coil.datasource] url`, `username`, `password` (Spring's `spring.datasource.*`), with the usual property sources and `${...}` placeholders. Without a URL there is no `DataSource` (Spring Boot's embedded fallback was H2, which Coil does not have). |
| `DataSource` | An auto-configured bean with a small pool (HikariCP's role: `coil.datasource.hikari.maximum-pool-size`, default 10). Logs `HikariPool-1 - Starting...` / `Start completed.` |
| `JdbcTemplate` | An auto-configured bean for `@Autowired`: `update`, `execute`, `queryForObject(sql, Class<T>, args...)`, `queryForList`, `queryForMap`, `query(sql, RowMapper<T>, args...)`, `batchUpdate`, `update(PreparedStatementCreator, KeyHolder)`. `SQLException`s are translated to Spring's `DataAccessException` tree by SQLState (`DuplicateKeyException`, `BadSqlGrammarException`, `EmptyResultDataAccessException`, ...). |
| Initialization | `spring.sql.init`: `schema.sql`, then `data.sql`, from the project's resources, split on `;` as `ScriptUtils` does. |
| `@Transactional` | Spring's defaults: REQUIRED propagation, rollback on unchecked exceptions, one connection bound to the thread for the transaction. |

## 7c. Entities and repositories (planned)

`@Entity`, `@Table`, `@Id`, `@GeneratedValue(IDENTITY)`, `@Column`, `@Transient`;
`CrudRepository<T, ID>` / `ListCrudRepository` interfaces implemented at compile time;
derived queries (`findByEmail`, `findByAgeGreaterThan`, `existsBy`, `countBy`,
`deleteBy`); `@Query` with `?1` / `:name` parameters. Schema generation follows
`spring.jpa.hibernate.ddl-auto` (`none` by default for real databases).

## 7d. JSON ↔ tables (planned)

Entities are serialized with 5b's JSON writer and read with 5c's reader, so one class
serves as table row and request/response body. JSON columns (`json`/`jsonb`, MySQL
`JSON`, SQLite text) map to nested classes and collections.

## Coil-specific rules (override Spring)

- **No H2**; in-memory databases are SQLite.
- **No native client libraries**; the drivers are part of the runtime.
- Scanning and wiring errors stay **compile errors**, as in Phase 5.
