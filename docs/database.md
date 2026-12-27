# Databases

Coil connects an application to SQLite, PostgreSQL or MySQL, creates the tables for its entities,
and implements repositories for them, as Spring Boot does with Hibernate and Spring Data.

- [Connecting](#connecting)
- [Entities](#entities), [entities that extend others](#entities-that-extend-others) and [relations](#relations)
- [How tables are created](#how-tables-are-created)
- [Repositories](#repositories) and [`JdbcTemplate`](#jdbctemplate)
- [Transactions](#transactions)
- [Errors](#errors)
- [Not available yet](#not-available-yet)

## Connecting

Set the database in `application.toml`:

```toml
[database]
url = "jdbc:postgresql://localhost:5432/shop"
name = "shop"
pass = "${env.SHOP_DB_PASSWORD}"
```

| Setting | Default | Meaning |
| --- | --- | --- |
| `database.url` | none | The database, see below |
| `database.name`, `database.pass` | those in the URL | The user name and password to log in with. Not used by SQLite |
| `database.ddl-auto` | `update` | What to do about tables: see [How tables are created](#how-tables-are-created) |
| `database.pool.*` | | See [The connection pool](#the-connection-pool) |

| Database | URL |
| --- | --- |
| SQLite, in a file | `jdbc:sqlite:data/shop.db`, relative to the directory the program is run from. The directory must exist |
| SQLite, in memory | `jdbc:sqlite::memory:`. The data is gone when the application closes |
| PostgreSQL | `jdbc:postgresql://host:5432/shop` |
| MySQL | `jdbc:mysql://host:3306/shop` |

The `jdbc:` is optional, and `postgres://user:password@host/shop` works too. Options follow a
`?`, as in `?connectTimeout=5`, which is in seconds for PostgreSQL and milliseconds for MySQL.
MySQL users that log in with `caching_sha2_password`, its default, may need
`?allowPublicKeyRetrieval=true`.

The settings can also come from the [command line or the environment](applications.md#configuration),
for example `DATABASE_URL`.

`run` connects before it creates any component. If that fails, the application doesn't start.
It also doesn't start if it has entities but no `database.url`. Programs need no client library
for any of the databases. Connections aren't encrypted: TLS isn't supported yet.

The first build of a program with a database compiles SQLite, which takes a while. The result is
kept in `~/.cache/coil` (Windows: `%LOCALAPPDATA%\coil`) for all your projects.

### The connection pool

Requests that use the database at the same time need a connection each. They get them from
Coil's connection pool, **BurnBabyBurn**, which works like Spring Boot's HikariCP.

| Setting | Default | Meaning |
| --- | --- | --- |
| `database.pool.maximum-size` | `10` | How many connections there can be |
| `database.pool.connection-timeout` | `30s` | How long a call waits for one. Then it throws a `DataAccessResourceFailureException` |
| `database.pool.max-lifetime` | `30m` | A connection older than this is replaced. `0`: never |

- The first connection is opened at startup, and others when all are in use.
- A call of a repository has a connection until it returns, and a `@Transactional` method until it
  ends. So don't wait for slow things in a transaction.
- A component whose methods [run one at a time](web.md#threads) and that uses the database has a
  connection from the start of each method.
- **SQLite always has one connection,** as it lets only one write at a time. Transactions wait for
  each other.

## Entities

An entity is a class that stands for a table, with a field for each column:

```java
// src/shop/Customer.cl
module shop;

import coil.Getter;
import coil.Setter;
import coil.data.Column;
import coil.data.Entity;
import coil.data.GeneratedValue;
import coil.data.Id;
import coil.data.Table;
import coil.data.Transient;
import coil.util.Date;
import coil.util.List;

@Entity
@Table(name = "customers")
@Getter
@Setter
public class Customer {
    @Id
    @GeneratedValue
    private Int id;

    @Column(nullable = false, length = 100)
    private String fullName;

    @Column(name = "mail", unique = true)
    private String email;

    private Date birthday;

    @Transient
    private List<String> warnings;
}
```

| Annotation | Meaning |
| --- | --- |
| `@Entity` | The class has a table. `@Entity(name = "...")` changes its name |
| `@Table(name = "...")` | The table's name, if it isn't the class's. Also takes [`uniqueConstraints` and `indexes`](#unique-constraints-and-indexes) |
| `@Id` | The primary key. Every entity has exactly one |
| `@GeneratedValue` | The database numbers the rows. Only for an `Int` `@Id`. `strategy` can be `GenerationType.IDENTITY` or `AUTO`, which do the same |
| `@Column(name, nullable, unique, length)` | Details of a column. All are optional. `length` is for `String`s, and is 255 by default |
| `@Transient` | The field has no column |

Static fields have no column either. They are all in `coil.data`.

An application's entities are those in **its own package and the packages below it**, like its
[components](applications.md#components). An entity must be a class with a no-argument
constructor, and can't be generic, a record or a component. It can [extend another
entity](#entities-that-extend-others).

### Names

Names become lower case with underscores, also those you give in annotations: `OrderItem` is
`order_item`, and `fullName` is `full_name`. Coil quotes names, so an entity can be called
`Order` or `User`.

### Types

| Field | PostgreSQL | MySQL | SQLite |
| --- | --- | --- | --- |
| `String` | `varchar(length)` | `varchar(length)`, or `mediumtext` or `longtext` if long | `varchar(length)` |
| `Int` | `bigint` | `bigint` | `bigint` |
| `Double` | `double precision` | `double` | `double` |
| `Float` | `real` | `float` | `float` |
| `Boolean` | `boolean` | `boolean` | `boolean` |
| `Char` | `char(1)` | `char(1)` | `char(1)` |
| `Date` | `date` | `date` | `date` |
| `DateTime` | `timestamp(6)` | `datetime(6)` | `timestamp` |
| `Instant` | `timestamp(6) with time zone` | `datetime(6)` | `timestamp` |
| `UUID` | `uuid` | `char(36)` | `char(36)` |
| Any, [as JSON](#json-columns) | `jsonb` | `json` | `text` |

Fields can also hold [embedded objects](#embedded-objects) and refer to [other
entities](#relations). Mark a field of any other type `@Transient`, or store it as JSON.

### Unique constraints and indexes

`unique = true` covers one column. For several together, and for indexes, `@Table` takes
`uniqueConstraints` and `indexes`, as in JPA:

```java
// src/shop/Chat.cl
module shop;

import coil.data.Entity;
import coil.data.GeneratedValue;
import coil.data.Id;
import coil.data.Index;
import coil.data.JoinColumn;
import coil.data.ManyToOne;
import coil.data.Table;
import coil.data.UniqueConstraint;
import coil.util.DateTime;

@Entity
@Table(name = "chats",
       uniqueConstraints = @UniqueConstraint(columnNames = {"user_a_id", "user_b_id"}),
       indexes = {@Index(columnList = "created_at"),
                  @Index(name = "ix_chats_recent", columnList = "user_a_id, created_at DESC")})
public class Chat {
    @Id
    @GeneratedValue
    private Int id;

    @ManyToOne
    @JoinColumn(name = "user_a_id") // without it, the column of userA is usera_id
    private Customer userA;

    @ManyToOne
    @JoinColumn(name = "user_b_id")
    private Customer userB;

    private DateTime createdAt;
}
```

Give several of either in braces. Their arguments:

| Annotation | Arguments |
| --- | --- |
| `@UniqueConstraint` | `columnNames`, and `name` |
| `@Index` | `columnList`, in which each column can be followed by `ASC` or `DESC`, and `name` and `unique` |

- They name **columns**, not fields: `created_at`, not `createdAt`. That includes the columns of
  relations, of [embedded objects](#embedded-objects) and of superclasses.
- Without a `name`, Coil makes one from the table and columns, such as `UK5f0c...` or `IDX81ab...`.
  A name can have up to 63 characters, and all tables of the database share them.
- A constraint with a `null` in one of its columns doesn't stop duplicates, as the database decides.
- With [`InheritanceType.JOINED`](#entities-that-extend-others), a constraint of a subclass goes to
  the table that has the columns, which must all be in one. With `SINGLE_TABLE`, the topmost class
  can name the columns of its subclasses. With `TABLE_PER_CLASS`, declare them on each class that
  has a table.
- `@JoinTable` takes `uniqueConstraints` too.
- A duplicate throws [`DataIntegrityViolationException`](#errors).
- MySQL keys hold 3072 bytes, which is 768 characters. Give long `String` columns in them a
  smaller `length`, or the application doesn't start.

Mistakes, such as a column that the table doesn't have, are compile errors.

### Embedded objects

An object of an `@Embeddable` class has no table. Its fields are columns of the entity that holds
it:

```java
// src/shop/Address.cl
module shop;

import coil.Getter;
import coil.Setter;
import coil.data.Embeddable;

@Embeddable
@Getter
@Setter
public class Address {
    private String city;
    private String street;
}
```

```java
// src/shop/Shop.cl
@Entity
@Getter
@Setter
public class Shop {
    @Id
    @GeneratedValue
    private Int id;

    @Embedded
    private Address address;

    @Embedded
    @AttributeOverride(name = "city", column = @Column(name = "billing_city"))
    @AttributeOverride(name = "street", column = @Column(name = "billing_street"))
    private Address billing;
}
```

The table has the columns `city`, `street`, `billing_city` and `billing_street`.

- `@Embedded` is optional.
- Two columns can't have the same name, which is a compile error. `@AttributeOverride` replaces the
  `@Column` of one field. `@AttributeOverrides({...})` takes several.
- An embeddable can hold another. Name its fields with a dot: `name = "at.lat"`.
- **If all its columns are `null`, the object is `null`** when it is loaded.
- Queries go into it as into a relation: `findByAddressCity(city)`, `Sort.by("address.city")`.
- It can't have an `@Id` or relations.

### JSON columns

`@JdbcTypeCode(SqlTypes.JSON)`, Hibernate's annotation, stores a field as JSON:

```java
import coil.data.JdbcTypeCode;
import coil.data.SqlTypes;

@JdbcTypeCode(SqlTypes.JSON)
private List<String> tags;

@JdbcTypeCode(SqlTypes.JSON)
private Map<String, Int> stock;
```

The field can be a `List`, `Set`, `Map`, builtin type or class of yours, written and read as in the
[web server's JSON](web.md#json), with the same annotations. A name of a query method can only ask
whether it is there: `findByTagsIsNull()`. For more, use the database's JSON functions in a
[`@Query`](#your-own-sql).

## Entities that extend others

An entity can extend another. A query for the superclass finds objects of all its subclasses, each
with its own class:

```java
// src/zoo/Animal.cl
@Entity
@Getter
@Setter
public abstract class Animal {
    @Id
    @GeneratedValue
    private Int id;
    private String name;

    public abstract String sound();
}
```

```java
// src/zoo/Dog.cl
@Entity
@Getter
@Setter
public class Dog extends Animal {
    private Boolean trained;

    @Override
    public String sound() { return "woof"; }
}
```

```java
@Repository
public interface AnimalRepository extends JpaRepository<Animal, Int> {}

animals.save(new Dog());
for (Animal a : animals.findAll()) {
    if (a instanceof Dog d) log.info("{} {}", a.sound(), d.isTrained());
}
```

A repository for `Dog` finds only dogs, and those that extend `Dog`. Relations can refer to any
class of the hierarchy. `@Inheritance(strategy = ...)` on the topmost entity chooses the tables:

| `InheritanceType` | Tables |
| --- | --- |
| `SINGLE_TABLE`, the default | One for all classes, with the columns of all. A column `dtype` has the class |
| `JOINED` | One for each class, with the columns it adds and the id |
| `TABLE_PER_CLASS` | One for each class that isn't abstract, with all its columns |

- With `SINGLE_TABLE`, the columns of subclasses can always be `null` in the database, also with
  `nullable = false`.
- `@DiscriminatorColumn(name = "...")` on the topmost entity names the `dtype` column, and
  `@DiscriminatorValue("...")` on a class changes its value, which is the entity's name.
- With `TABLE_PER_CLASS`, the program has to assign the ids, for example `UUID`s. The database
  can't check relations that refer to such a class if others extend it.
- Two classes of a hierarchy can have a column of the same name, if it has the same type.
- A `@Query` for a superclass can select only the ids: Coil then loads the entities. Without the
  `dtype` column it does so anyway.
- `save` refuses an object of a subclass that isn't an `@Entity`.

### Shared fields

`@MappedSuperclass` is for fields that several entities have in common. It has no table, and its
fields become columns of each entity that extends it:

```java
@MappedSuperclass
@Getter
@Setter
public abstract class BaseEntity {
    @Id
    @GeneratedValue
    private Int id;
    private DateTime created;
}

@Entity
public class Invoice extends BaseEntity {
    private Double total;
}
```

It can have `@ManyToOne` and `@OneToOne` fields, but not `@OneToMany` or `@ManyToMany`. Fields of a
superclass with neither annotation aren't stored.

## Relations

An entity can refer to others. Here a customer has orders, and orders have tags:

```java
// src/shop/Customer.cl
@Entity
@Getter
@Setter
public class Customer {
    @Id
    @GeneratedValue
    private Int id;
    private String name;

    @OneToMany(mappedBy = "customer", cascade = CascadeType.ALL, orphanRemoval = true)
    private List<Order> orders = new List<>();
}
```

```java
// src/shop/Order.cl
@Entity
@Table(name = "orders")
@Getter
@Setter
public class Order {
    @Id
    @GeneratedValue
    private Int id;
    private String title;

    @ManyToOne(optional = false)
    private Customer customer;

    @ManyToMany
    private Set<Tag> tags = new Set<>();
}
```

| Annotation | On a field of type | Stored as |
| --- | --- | --- |
| `@ManyToOne` | An entity | A column with its id, `customer_id` here |
| `@OneToOne` | An entity | The same, and the column is unique |
| `@OneToMany(mappedBy = "...")` | `List` or `Set` of entities | Nothing: `mappedBy` names the other entity's `@ManyToOne` field |
| `@ManyToMany` | `List` or `Set` of entities | A table with pairs of ids, `orders_tags` here |
| `@ManyToMany(mappedBy = "...")` | `List` or `Set` of entities | Nothing: `mappedBy` names the other entity's `@ManyToMany` field |

These arguments are optional:

- `cascade` says what else is done to the other entity: `CascadeType.PERSIST` (saved when this one
  is new), `MERGE` (saved when this one is updated), `REMOVE` (deleted with it) or `ALL`. Give
  several in braces: `cascade = {CascadeType.PERSIST, CascadeType.MERGE}`.
- `orphanRemoval = true`, for `@OneToMany`, deletes the rows that are no longer in the collection
  when you save.
- `optional = false`, for the first two, means that the field can't be `null`.
- `@JoinColumn(name, nullable, unique)` next to `@ManyToOne` or `@OneToOne` changes the column.
- `@JoinTable(name = "...", joinColumns = @JoinColumn(name = "..."), inverseJoinColumns =
  @JoinColumn(name = "..."))` next to `@ManyToMany` changes the table. `joinColumns` is this
  entity's column. It also takes `uniqueConstraints`.

The database checks that the entities exist (foreign keys). Deleting one that others still refer to
throws `DataIntegrityViolationException`.

### Loading

**Relations are loaded together with the entity, one level deep.** Nothing is loaded later, when
it is first used, so there is no `LazyInitializationException`, and `fetch` has no effect. Coil
loads a relation for all rows with one query, not one per row.

**The entities in a relation don't have their own relations.** Load a customer, and you get their
orders, but not the orders' tags or lines:

- A collection of theirs is `null`, which means "not loaded".
- An entity they refer to is a **reference**: it has its id, and every other field is `null`.
  So each order's `getCustomer()` has the customer's id, but not their name.

Find what you need by its id, or with a query such as `orders.findByCustomer(customer)`. Circular
relations therefore can't cause trouble, and JSON stays finite:

```json
{"id":1,"name":"Ann","orders":[{"id":1,"title":"tea","customer":{"id":1,"name":null,"orders":null},"tags":null}]}
```

`save` stores only a reference's id, even with `cascade`, so its empty fields never overwrite the
row. Saving a reference by itself throws `InvalidDataAccessApiUsageException`.

Entities with many rows on the other side are slow to load this way. Leave out the collection then,
and use a query such as `orders.findByCustomer(customer, page)`.

### Saving

```java
Customer ann = new Customer();
ann.setName("Ann");
Order tea = new Order();
tea.setTitle("tea");
ann.setOrders(List.of(tea));
ann = customers.save(ann); // and the order, as orders has cascade = CascadeType.ALL
```

- You needn't call `tea.setCustomer(ann)`: saving a customer makes it the customer of its orders.
- Without `cascade`, save the other entity first. Otherwise `save` throws
  `InvalidDataAccessApiUsageException` ("object references an unsaved transient instance").
- A collection that is `null` is left as it is in the database. **An empty one is not:** with
  `orphanRemoval`, or for a `@ManyToMany`, saving it removes everything. Mind this if you save an
  entity from a request's JSON, where a missing list keeps the value that the class gives it.
- Changes to a collection with `mappedBy` are stored only by `cascade` and `orphanRemoval`. For a
  `@ManyToMany`, change and save the side without `mappedBy`.
- It all happens in one transaction.
- [Constraints](web.md#validation) on the entity, such as `@NotBlank`, are checked first. An invalid
  one isn't stored: `save` throws a `ConstraintViolationException`. They don't change the table.

### Entities that can't contain each other

Objects are values, so two entities can't hold each other in plain fields, and an entity can't
hold one of its own kind. These are compile errors. Use a collection on one side, or an `Int`
field with the id. `@OneToOne` therefore has no `mappedBy`: declare it on one side, and find the
other with a query.

### In queries

Names of query methods can go through `@ManyToOne` and `@OneToOne` fields, and so can `Sort`:

```java
@Repository
public interface OrderRepository extends JpaRepository<Order, Int> {
    List<Order> findByCustomer(Customer customer, Pageable page);

    List<Order> findByCustomerNameIgnoreCaseOrderByTitle(String name);

    Int deleteByCustomerId(Int id);
}
```

`orders.findAll(Sort.by("customer.name"))` sorts by the customers' names. If a name could be read in
two ways, write `_` where it goes into the other entity: `findByCustomer_Name`.

## How tables are created

When an application starts, it compares its entities with the database. `database.ddl-auto` says
what happens then:

| Value | Meaning |
| --- | --- |
| `update` | Create missing tables, and add missing columns, unique constraints and indexes to tables that exist |
| `validate` | Change nothing. Don't start if a table or column is missing |
| `none` | Don't look |

- Nothing is ever dropped or changed. Tables, columns and indexes that no entity has are ignored.
- A constraint or index is there if the table has one with its name, or with the same columns in
  the same order and the same uniqueness. So changing the columns of a named one has no effect.
- If rows that exist already are duplicates, a new unique constraint can't be added, and the
  application doesn't start. The message names the table and columns.
- SQLite can't add a constraint to a table, so Coil makes unique constraints as unique indexes there.
- `validate` doesn't look at constraints and indexes, as Hibernate's doesn't.
- Coil doesn't notice that a column has another type or length than its field, or that a field
  was renamed, which adds a new column. Change such tables yourself.
- A new field with `nullable = false` can't be added to a table that has rows, as they would have
  no value for it. The application then doesn't start. MySQL gives the rows `0` or an empty text
  instead, but refuses for dates.
- The default is `update`, unlike in Spring Boot, where it is `none` for these databases. Use
  `validate` or `none` in production if you change the tables with scripts.

The log shows what was done. To see the SQL as well, set the level of `coil.data` to `DEBUG`:

```
 INFO coil.data.Database : Connected to SQLite 3.55.0 at jdbc:sqlite:shop.db
DEBUG coil.data.Database : create table if not exists "customers" ("id" integer, "full_name" varchar(100) not null, "mail" varchar(255) unique, "birthday" date, primary key ("id"))
 INFO coil.data.Database : Created table 'customers' for entity 'shop.Customer'
```

Mistakes in entities are compile errors:

```
entity 'shop.Note' has no identifier: mark a field with @Id
entity 'shop.b.Item' uses table 'item', which entity 'shop.a.Item' already does; name one with @Table(name = "...")
```

## Repositories

A repository reads and writes the rows of one entity. Declare an interface that extends
`JpaRepository<Entity, Id>`, and Coil implements it:

```java
// src/shop/CustomerRepository.cl
module shop;

import coil.data.JpaRepository;
import coil.data.Page;
import coil.data.Pageable;
import coil.util.Date;
import coil.util.List;
import coil.util.Optional;

public interface CustomerRepository extends JpaRepository<Customer, Int> {
    Optional<Customer> findByEmail(String email);
    List<Customer> findByBirthdayAfterOrderByFullName(Date day);
    Page<Customer> findByFullNameContainingIgnoreCase(String part, Pageable page);
    Boolean existsByEmail(String email);
}
```

It is a [component](applications.md#components), so inject it with `@Autowired`. It needs no
annotation. `@Repository("name")` gives it another name.

```java
// src/shop/CustomerService.cl
module shop;

import coil.boot.Autowired;
import coil.boot.Service;

@Service
public class CustomerService {
    @Autowired
    private CustomerRepository customers;

    public Customer register(String name, String email) {
        Customer c = new Customer();
        c.setFullName(name);
        c.setEmail(email);
        return customers.save(c);
    }

    public void rename(Int id, String name) {
        Customer c = customers.findById(id).orElseThrow();
        c.setFullName(name);
        customers.save(c);
    }
}
```

### Use what `save` returns

Coil's [objects are values](coming-from-spring.md#objects-are-values), so a repository gives you
copies of rows, and gets copies from you. Two habits from JPA don't work:

- **The object you pass to `save` doesn't get the new id.** The one it returns has it. Write
  `c = customers.save(c);`.
- **Changing an entity never changes its row,** not even in a `@Transactional` method. Call
  `save`.

### Methods

Every repository has these:

| Method | Does |
| --- | --- |
| `T save(T)` | Inserts the entity if its id is `null`, else updates its row |
| `List<T> saveAll(entities)` | Saves all, or none if one fails |
| `Optional<T> findById(id)` | The entity, or an empty [`Optional`](standard-library.md#optional) |
| `Boolean existsById(id)` | |
| `List<T> findAll()`, `findAllById(ids)` | |
| `List<T> findAll(Sort)`, `Page<T> findAll(Pageable)` | See [Sorting and pages](#sorting-and-pages) |
| `Int count()` | |
| `void delete(T)`, `deleteById(id)` | Does nothing if there is no such row |
| `void deleteAll()`, `deleteAll(entities)`, `deleteAllById(ids)` | |

- `save` with an id that no row has inserts the row if your program chooses the ids. If the id is
  a `@GeneratedValue`, somebody deleted the row, and `save` throws
  `ObjectOptimisticLockingFailureException`.
- An interface can extend `CrudRepository` instead, which lacks the two methods with `Sort` and
  `Pageable`.
- Repositories can have `default` methods, and can share methods through a generic interface:
  `interface Named<T, ID> extends JpaRepository<T, ID> { List<T> findByName(String name); }`.

### Queries from method names

The name of a method says what it does, as in Spring Data:

| Start | Returns |
| --- | --- |
| `findBy`, also `readBy`, `getBy`, `queryBy`, `searchBy` | `T` (`null` if there is none), `Optional<T>`, `List<T>` or `Page<T>` |
| `findFirstBy`, `findTop10By` | The same, at most 1 or 10 rows |
| `countBy` | `Int` |
| `existsBy` | `Boolean` |
| `deleteBy`, `removeBy` | `void`, or `Int`: how many |

Conditions follow, joined with `And` and `Or`. `And` binds more tightly. Each is a field of the
entity, and one of these words:

| Word | Matches | Parameters |
| --- | --- | --- |
| none, `Is`, `Equals` | Equal. `null` matches rows without a value | 1 |
| `Not` | Not equal | 1 |
| `LessThan`, `LessThanEqual`, `GreaterThan`, `GreaterThanEqual`, `Before`, `After` | | 1 |
| `Between` | From the first value to the second, both included | 2 |
| `In`, `NotIn` | One of a `List` or `Set` | 1 |
| `StartingWith`, `EndingWith`, `Containing`, `NotContaining` | Part of a `String` | 1 |
| `Like`, `NotLike` | A pattern, in which `%` is any text and `_` any character | 1 |
| `IsNull`, `IsNotNull`, `True`, `False` | | 0 |

- `IgnoreCase` after a condition ignores case, and `AllIgnoreCase` at the end does so for all.
- `OrderBy` and fields, each with `Asc` or `Desc` if you like, come last:
  `findByCityOrderByAgeDescName`.
- A find method can take a `Sort` or `Pageable` as its last parameter.
- A method that returns one entity throws `IncorrectResultSizeDataAccessException` if several
  rows match. Use `findFirstBy` to take one of them.
- On MySQL, text comparisons ignore case anyway, as its tables do by default.

Names and types are checked when you compile:

```
no query for repository method 'findByMail': there is no property 'mail' in entity 'shop.Customer' (it has id, fullName, email, birthday)
parameter 'age' of 'findByAge' must be 'Int' for property 'age', not 'String'
```

### Sorting and pages

```java
List<Customer> sorted = customers.findAll(Sort.by("fullName").descending().and(Sort.by("id")));

Page<Customer> page = customers.findAll(PageRequest.of(0, 20, Sort.by("fullName")));
log.info("{} of {} customers", page.getNumberOfElements(), page.getTotalElements());
while (page.hasNext()) {
    page = customers.findAll(page.nextPageable());
    for (Customer c : page.getContent()) log.info(c.getFullName());
}
```

`Sort`, `PageRequest`, `Pageable` and `Page` are in `coil.data`. Pages are numbered from 0.
`Sort.by` takes the names of fields, and a name that the entity doesn't have throws
`PropertyReferenceException` when the query runs. Without a `Sort`, the database returns rows in
any order it likes.

A `Page` has `getContent`, `getTotalElements`, `getTotalPages`, `getNumber`, `getSize`,
`getNumberOfElements`, `hasContent`, `hasNext`, `hasPrevious`, `isFirst`, `isLast`,
`nextPageable`, `previousPageable`, `forEach` and `map`. A handler can return one, and [take a
`Pageable`](web.md#pageable-and-sort):

```json
{"content":[],"totalElements":0,"totalPages":0,"size":20,"number":0,"numberOfElements":0,"first":true,"last":true,"empty":true}
```

### Your own SQL

`@Query` runs SQL that you write. JPQL isn't supported, so `nativeQuery = true` is required, and
the query has the names of tables and columns, not of classes and fields:

```java
// src/shop/ReportRepository.cl
module shop;

import coil.data.CrudRepository;
import coil.data.Modifying;
import coil.data.Param;
import coil.data.Query;
import coil.util.Date;
import coil.util.List;
import coil.util.Optional;

public interface ReportRepository extends CrudRepository<Customer, Int> {
    @Query(value = "select * from customers where birthday < :day order by birthday", nativeQuery = true)
    List<Customer> bornBefore(Date day);

    @Query(value = "select full_name from customers where id in :ids", nativeQuery = true)
    List<String> names(@Param("ids") List<Int> customerIds);

    @Query(value = "select max(birthday) from customers", nativeQuery = true)
    Optional<Date> youngest();

    @Modifying
    @Query(value = "delete from customers where mail is null", nativeQuery = true)
    Int deleteWithoutEmail();
}
```

- Parameters are `:name`, after the method's parameter or its `@Param`, or `?1` by position.
  Their values are never pasted into the SQL. A `List` or `Set` becomes `(1, 2, 3)`.
- The result is an entity, or the first column as a `String`, `Int`, `Date` or other column type,
  or an `Optional` or `List` of those. A query for entities must return all their columns.
- A query that changes rows needs `@Modifying`, and returns `void` or the number of rows.
- Coil checks the parameters when you compile, but not the SQL.

## `JdbcTemplate`

For SQL that belongs to no entity, ask for a `JdbcTemplate`, in a constructor or with `@Autowired`:

```java
// src/shop/Stats.cl
module shop;

import coil.boot.Repository;
import coil.data.JdbcTemplate;
import coil.data.RowMapper;
import coil.util.List;

@Repository
public class Stats {
    private final JdbcTemplate jdbc;
    private final RowMapper<String> line = (row, n) -> n + ". " + row.getString("city") + ": " + row.getInt("shops");

    public Stats(JdbcTemplate jdbc) {
        this.jdbc = jdbc;
    }

    public List<String> cities(Int least) {
        return jdbc.query("select city, count(*) as shops from shop group by city having count(*) >= ?", line, least);
    }

    public Int shops() {
        return jdbc.queryForObject("select count(*) from shop", Int.class);
    }

    public Int rename(String from, String to) {
        return jdbc.update("update shop set city = ? where city = ?", to, from);
    }
}
```

| Method | Returns |
| --- | --- |
| `execute(sql)` | Nothing |
| `update(sql, args...)` | How many rows it changed |
| `batchUpdate(sql, List<List<T>>)` | The same, for each list of arguments |
| `query(sql, rowMapper, args...)` | A `List` with what the mapper makes of each row |
| `queryForObject(sql, rowMapper, args...)` | The same for the only row |
| `queryForObject(sql, Int.class, args...)` | The only column of the only row |
| `queryForList(sql, String.class, args...)` | A `List` of the only column |
| `queryForList(sql, args...)` | A `List<Map<String, Object>>`: each row by column name |
| `queryForMap(sql, args...)` | The only row as such a `Map` |

- Arguments replace each `?`, on every database. They are never pasted into the SQL.
- A `RowMapper` gets a `ResultSet` and the row's number, from 0. `getString`, `getInt`, `getDouble`,
  `getFloat`, `getBoolean`, `getDate`, `getDateTime`, `getInstant`, `getUUID` and `getObject` take a
  column's name or its number, from 1. **They return `null` for `NULL`**, where JDBC's `getInt`
  returns 0.
- `queryForObject` and `queryForMap` throw `EmptyResultDataAccessException` if there is no row, and
  `IncorrectResultSizeDataAccessException` if there are several.
- In a [transaction](#transactions) it uses the same connection as the repositories. Its errors are
  [the same](#errors) too.

## Transactions

Every call of a repository is all or nothing by itself. Put `@Transactional` on a component's
method to make several calls succeed or fail together:

```java
// src/shop/MergeService.cl
module shop;

import coil.boot.Autowired;
import coil.boot.Service;
import coil.data.Transactional;

@Service
public class MergeService {
    @Autowired
    private CustomerRepository customers;

    @Transactional
    public void merge(Int from, Int into) {
        Customer old = customers.findById(from).orElseThrow();
        Customer kept = customers.findById(into).orElseThrow();
        String email = old.getEmail();
        customers.delete(old);
        kept.setEmail(email);
        customers.save(kept); // if this fails, the old customer is still there
    }
}
```

- Returning commits. An exception rolls back, except a checked one (an `Exception` that isn't a
  `RuntimeException`), which commits, as in Spring.
- On a class, it applies to all its public methods, but not to `@PostConstruct` and `@PreDestroy`.
- A `@Transactional` method that another one calls joins its transaction. If the inner one fails,
  or a statement does, the whole transaction rolls back, even if you catch the exception. The
  outer method then throws `UnexpectedRollbackException`.
- Calls within the same object count too. In Spring, they bypass the annotation.
- `readOnly` is accepted and does nothing. There are no other settings, such as `propagation`.

## Errors

Database errors are `DataAccessException`s, which are `RuntimeException`s and need no import:

| Exception | When |
| --- | --- |
| `DataIntegrityViolationException` | A duplicate in a `unique` column or constraint, a missing value, a text that is too long |
| `IncorrectResultSizeDataAccessException` | One result was expected, and there are several |
| `EmptyResultDataAccessException` | A `JdbcTemplate` found no row where one was expected |
| `ObjectOptimisticLockingFailureException` | `save` found that the row is gone |
| `CannotAcquireLockException` | Another program holds a lock, or a deadlock |
| `DataAccessResourceFailureException` | The database can't be reached |
| `InvalidDataAccessResourceUsageException` | Wrong SQL, or a missing table or column |
| `InvalidDataAccessApiUsageException` | A `null` id or entity, or a `null` that can't be compared |

```java
try {
    customers.save(c);
} catch (DataIntegrityViolationException e) {
    log.warn("{} is taken", c.getEmail());
}
```

If the server closes the connection, or restarts, the application connects again for the next
call. A call that was running fails.

To see the SQL that repositories run, set the level of `coil.data` to `DEBUG`:

```toml
[logging.level]
"coil.data" = "DEBUG"
```

## Not available yet

- `@OrderBy`, composite keys, collections of embeddables, and loading relations later (`FetchType.LAZY`)
- Query methods that search in a collection, such as `findByTagsLabel`. Use `@Query`
- JPQL, `Specification`, `@Version`, `BeanPropertyRowMapper` and `NamedParameterJdbcTemplate`
- Several databases in one application
