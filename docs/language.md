# Language

Coil's syntax and rules are Java's unless this page says otherwise. If you know Java, start
with [Coming from Java and Spring](coming-from-spring.md), which covers only the differences.

- [Files and packages](#files-and-packages)
- [The entry class and `main`](#the-entry-class-and-main)
- [Types and literals](#types-and-literals)
- [`null`](#null)
- [Operators](#operators)
- [Statements](#statements)
- [Arrays](#arrays)
- [Classes and objects](#classes-and-objects)
- [Enums](#enums)
- [Records](#records)
- [Nested and anonymous classes](#nested-and-anonymous-classes)
- [Inheritance and interfaces](#inheritance-and-interfaces)
- [`Object`, `instanceof` and casts](#object-instanceof-and-casts)
- [Generics](#generics)
- [Lambdas](#lambdas)
- [Exceptions](#exceptions)
- [Runtime errors](#runtime-errors)
- [Not supported yet](#not-supported-yet)

## Files and packages

Source files end in `.cl`, are UTF-8, and live in a package directory under `src/`. Each file
starts with its package, followed by its imports and its classes:

```java
module shop.orders;             // this file is in src/shop/orders/

import coil.util.List;          // a library class
import shop.Customer;           // a project class

public class Order { }          // must be in Order.cl, because it is public
class OrderLine { }             // a file can hold more classes
```

- The package must match the directory.
- Import one class at a time. There is no `import a.*;`.
- Classes in the same package need no import. Neither do `Int`, `Float`, `Double`, `Boolean`,
  `Char`, `String`, `Object`, `Class`, `Runnable`, `Comparable` and the
  [exception classes](#the-exception-classes).
- Annotations are imported too: `@Logger` needs `import coil.Logger;`. `@Override` doesn't.
- The package `coil` is reserved for the library.

## The entry class and `main`

Exactly one file in a project starts with `entry` instead of `module`, naming the package and
the class whose `main` runs:

```java
entry shop.ShopApp;
```

`main` can be static or not. If it isn't, it runs on a new instance of the entry class, which
then needs a no-argument constructor. It returns `void`, or an `Int` that becomes the exit
code, and takes one of these parameter lists:

```java
void main()
void main(List<String> args)
void main(Int argc, List<String> argv)
```

The arguments don't include the program's name.

## Types and literals

| Type | Holds | Literals |
| --- | --- | --- |
| `Int` | 64-bit integer. Wraps around on overflow | `42`, `0xFF`, `0b1010`, `1_000_000` |
| `Double` | 64-bit floating point | `1.5`, `1e-3` |
| `Float` | 32-bit floating point | `1.5`, where a `Float` is expected |
| `Boolean` | `true` or `false` | `true`, `false` |
| `Char` | One Unicode code point | `'a'`, `'\n'` |
| `String` | UTF-8 text | `"text"` |

Escapes in strings and characters are `\n`, `\t`, `\r`, `\0`, `\\`, `\"` and `\'`. Other
characters can be written directly.

`Int` converts to `Float` and `Double` by itself, and `Float` to `Double`. The other direction
needs a cast: `(Int) 3.99` is `3`.

`final` works as in Java on fields, locals and parameters.

`var` declares a local whose type is its value's: `var names = new List<String>();`. It needs a
value, and that value cannot be `null`, a lambda or `{...}`.

## `null`

Every variable, field, parameter and return value can be `null`, including an `Int`. That is
how code tells "absent" from `0` or `""`. A field or local without an initializer starts as
`null`.

```java
Int count;                          // null
if (count == null) {
    count = 0;
}
log.info("{}", count + 1);          // 1
```

- `==` and `!=` accept `null` and never fail.
- `"total: " + x` and `log` print it as `null`.
- Any other use of `null` as a value raises `NullPointerException`: arithmetic, `<`, a
  condition, or calling a method on it. The message quotes your source:
  `NullPointerException: 'find("bob")' is null`.

## Operators

From lowest to highest precedence:

| Operators | Operands |
| --- | --- |
| `=` | Assignment, also as an expression: `a = b = 1` |
| `? :` | A `Boolean` and two values: `n > 1 ? "many" : "one"` |
| `\|\|` | `Boolean` |
| `&&` | `Boolean` |
| `\|` | Two `Int`s, or two `Boolean`s |
| `^` | Two `Int`s, or two `Boolean`s |
| `&` | Two `Int`s, or two `Boolean`s |
| `==` `!=` | Numbers, `null`, or two values of the same type |
| `<` `<=` `>` `>=` `instanceof` | Numbers, or two `Char`s. `instanceof` takes any value |
| `<<` `>>` `>>>` | `Int`s |
| `+` `-` | Numbers. `+` also joins text when either side is a `String` |
| `*` `/` `%` | Numbers. `%` takes `Int` only |
| `!` `-` `~` `(Type)` | `!` takes a `Boolean`, `-` a number, `~` an `Int` |
| `[ ]` | An array and an `Int` index |
| `++` `--` | A variable that holds a number or a `Char`, before or after it |

- `Int / Int` is an integer: `7 / 2` is `3`. Dividing an `Int` by zero raises
  `ArithmeticException`.
- `==` compares `String`s by their text, and objects by identity. Compare the contents of
  objects with `equals`, and the order of strings with `compareTo`.
- Operands are evaluated from left to right.
- `x += y` is short for `x = x + y`, and `-=`, `*=`, `/=` and `%=` work alike. `x` is evaluated once,
  and the result is converted to its type: after `Int n = 7; n *= 1.5;`, `n` is `10`.
- `x++` adds 1 and gives the old value of `x`; `++x` gives the new one.
- `? :` evaluates only the side it chooses. If both are numbers, the result has the wider type:
  `true ? 1 : 2.5` is `1.0`. `(a ? dog : cat).rename("Rex")` changes a copy unless `dog` and `cat`
  are variables of the same type.
- `&`, `|` and `^` on `Boolean`s evaluate both sides. Shifts use the low 6 bits of the count, so
  `1 << 64` is `1`; `>>>` fills with zeros, `>>` with the sign bit.
- `&=`, `|=`, `^=`, `<<=`, `>>=` and `>>>=` work like `+=`.

## Statements

The statements are `if`/`else`, `while`, `do`/`while`, `for`, the enhanced `for`, `switch`,
`break`, `continue`, `return`, `throw`, `try`/`catch`, blocks and variable declarations.

```java
for (Int i = 0; i < 3; i++) {
    log.info("{}", i);
}

for (String name : List.of("ann", "bob")) {
    log.info(name);
}
```

The enhanced `for` works on arrays and on any `List`, `Set` or `Collection`. The loop variable
is a copy of the element. Adding to or removing from the collection during the loop raises
`ConcurrentModificationException`.

`break` leaves the innermost loop or `switch`, and `continue` starts the loop's next round:

```java
Int sum = 0;
for (Int n : List.of(3, -1, 4, 0, 5)) {
    if (n < 0) {
        continue;
    }
    if (n == 0) {
        break;
    }
    sum = sum + n;
}
log.info("{}", sum);                // 7
```

A label names a statement, so that `break` can leave it and `continue` can go on with an outer
loop:

```java
outer:
for (Int i = 0; i < 3; i++) {
    for (Int j = 0; j < 3; j++) {
        if (i * j == 2) {
            break outer;
        }
    }
}
```

### `switch`

`switch` takes an `Int`, `Char`, `String` or enum value. A case is a constant: a literal, a
`static final` field, or an enum constant by its name alone. With `case ... :` the cases fall
through until a `break`, as in Java. With `case ... ->` only one case runs:

```java
switch (day) {
    case "sat", "sun" -> log.info("weekend");
    default -> log.info("weekday");
}
```

A `switch` expression gives a value. It must cover every value: with a `default`, or with all
the constants of an enum. A case with a block gives its value with `yield`:

```java
String grade = switch (score / 10) {
    case 10, 9 -> "A";
    case 8 -> "B";
    default -> {
        log.info("low score {}", score);
        yield "C";
    }
};
```

A `null` value raises `NullPointerException`; there is no `case null`. Patterns in cases are not
supported.

### `try` with resources

Each resource is closed when the block ends, the last one first, also when it throws. A
resource implements `AutoCloseable`:

```java
public class Connection implements AutoCloseable {
    @Override
    public void close() { log.info("closed"); }
}

try (Connection a = new Connection(); Connection b = new Connection()) {
    // ...
}
```

`catch` clauses after it also catch what `close()` throws. If the block throws and then
`close()` throws too, the block's exception is the one that goes on; the other is dropped (Java
would add it with `addSuppressed`).

## Arrays

An array has a fixed length, set when it is created. `T[]` is an array of `T`:

```java
Int[] counts = new Int[3];          // [0, 0, 0]
String[] names = {"ann", "bob"};
Int[][] grid = new Int[2][3];
counts[1] = 5;
log.info("{} {}", counts.length, Arrays.toString(counts)); // 3 [0, 5, 0]
```

- A new array of `Int`, `Double` or `Float` starts with zeros, of `Boolean` with `false`, of
  `Char` with `'\0'`, and of other types with `null`.
- An index outside the array raises `ArrayIndexOutOfBoundsException`; a negative length,
  `NegativeArraySizeException`.
- Like objects, arrays are values: assigning one, or passing it to a method, copies it.
- `toString()` prints the type and identity (`Int[]@1b`), and `equals` compares identity, as
  in Java. `Arrays.toString`, `Arrays.equals` and `Arrays.hashCode` look at the elements.
- `coil.util.Arrays` has `toString`, `deepToString`, `sort`, `fill`, `asList`, `copyOf`,
  `copyOfRange`, `equals` and `hashCode`.
- In JSON, an array is a JSON array.

## Classes and objects

```java
public class Account {
    public static final Int LIMIT = 1000;

    private final String owner;
    private Int balance = 0;

    public Account(String owner) {
        this.owner = owner;
    }

    public Account(String owner, Int balance) {
        this(owner);
        this.balance = balance;
    }

    public Boolean withdraw(Int amount) {
        if (amount > balance) {
            return false;
        }
        balance = balance - amount;
        return true;
    }

    @Override
    public String toString() {
        return owner + ": " + balance;
    }
}
```

Constructors, overloading, `this(...)`, field initializers and `final` fields follow Java.
A static method of the same class can be called without the class name.

### Objects are copied

Assigning, passing or returning an object copies it, and each copy is destroyed when its
scope ends.

```java
Account a = new Account("ann", 100);
Account b = a;
b.withdraw(30);
log.info("{} / {}", a, b);          // ann: 100 / ann: 70
```

[Objects are values](coming-from-spring.md#objects-are-values) lists where copies are made,
how changes get lost, and the few things that are shared.

Because an object contains its fields, a class can't contain itself, directly or through
other classes. A field whose type is an interface, an abstract class or a class with
subclasses doesn't count, and neither does a collection:

```java
class Category {
    String name;
    List<Category> children = new List<>();
}
```

### Access

| Modifier | Visible in |
| --- | --- |
| `public` | Everywhere |
| `protected` | The same package and subclasses |
| none | The same package |
| `private` | The same class |

### `equals`, `hashCode` and `toString`

Every class has all three. By default `equals` is identity, and `toString()` looks like
`shop.Account@1`. Declare your own `equals(Object)` and `hashCode()` for classes you use as
`Map` keys or `Set` elements, or search for in a `List`:

```java
class Point {
    Int x;
    Int y;

    @Override
    public Boolean equals(Object o) {
        return o instanceof Point p && x == p.x && y == p.y;
    }

    @Override
    public Int hashCode() {
        return Objects.hash(x, y);
    }
}
```

### `@Getter` and `@Setter`

These generate accessors, as Lombok does. Put them on a class to cover every instance field,
or on one field.

```java
import coil.AccessLevel;
import coil.Getter;
import coil.Setter;

@Getter
@Setter
public class User {
    String name;                                    // getName(), setName(v)
    Boolean active;                                 // isActive(), setActive(v)
    final Int id = 1;                               // getId() only
    @Getter(AccessLevel.NONE) String password;      // setPassword(v) only
}
```

The levels are `PUBLIC` (the default), `PROTECTED`, `PACKAGE`, `PRIVATE` and `NONE`. A method
you write yourself wins over a generated one.

### Variable arguments

`Int... xs` accepts any number of `Int`s and is a `List<Int>` inside the method. You can also
pass a list directly.

```java
class Sums {
    static Int sum(Int... xs) {
        Int total = 0;
        for (Int x : xs) {
            total = total + x;
        }
        return total;
    }
}
```

### `synchronized` methods

Web requests and `@Scheduled` methods [run at the same time](web.md#threads). Only one thread at a
time runs a `synchronized` method of an object, or a `static synchronized` one of a class:

```java
public class Totals {
    private static Int sold = 0;

    public static synchronized void add(Int n) {
        sold += n;
    }

    public static synchronized Int get() {
        return sold;
    }
}
```

- Components whose methods change their fields are synchronized without it.
- A thread that is in one of the methods can call the others.
- Each copy of an object has a lock of its own.
- Constructors and abstract methods can't be `synchronized`, and there are no `synchronized` blocks.

## Enums

An enum has a fixed set of objects, its constants:

```java
public enum Color {
    RED("#ff0000"), GREEN("#00ff00");

    private String hex;

    Color(String hex) { this.hex = hex; }

    public String getHex() { return hex; }
}
```

- `values()`, `valueOf("RED")`, `name()`, `ordinal()` and `compareTo` work as in Java;
  `toString()` gives the name.
- `==` compares constants. An enum can be a `switch` value, a `Map` key, and sorted.
- The constructor is private, and fields are final: a constant cannot change, since every
  use of it gets a copy.
- A constant cannot have a body of its own (`RED { ... }`).
- In JSON, a request parameter, a path variable or `@Value`, a constant is its name.

## Records

A record is a class for plain data. Its components become private final fields, a
constructor, accessors, `equals`, `hashCode` and `toString`:

```java
public record Point(Int x, Int y) {
    public Point {
        if (x < 0) throw new IllegalArgumentException("x < 0");
    }

    public Int sum() { return x + y; }
}

Point p = new Point(1, 2);
log.info("{} {}", p, p.x());        // Point[x=1, y=2] 1
log.info("{}", p.equals(new Point(1, 2))); // true
```

The compact constructor (`public Point { ... }`) checks the arguments before they are stored.
A record can implement interfaces, but cannot extend a class or declare instance fields. In
JSON its components are the properties, and reading it calls its constructor: what the
constructor throws is a `400 Bad Request`.

## Nested and anonymous classes

A class, interface, enum or record can be declared inside another class. Inside the outer
class it is used by its name, elsewhere as `Outer.Inner`. Nested and outer classes can use
each other's private members. A `static` nested class has no outer object. Interfaces, enums
and records are always static.

```java
public class Shop {
    public static class Item {
        String name;
        Item(String name) { this.name = name; }
    }

    public enum Size { SMALL, LARGE }
}

Shop.Item item = new Shop.Item("pen");
```

### Inner classes

A nested class that isn't `static` is an inner class. Each of its objects keeps the outer
object it was created with, and its code can use that object's fields and methods by name,
or as `Outer.this`:

```java
public class Counter {
    Int total = 0;

    class Step {
        Int by;

        Step(Int by) { this.by = by; }

        void apply() { total = total + by; }     // Counter.this.total
    }

    Step big = new Step(100);                    // keeps this Counter
}

Counter c = new Counter();
Counter.Step one = c.new Step(1);                // keeps c
one.apply();
```

- `new Step(1)` inside `Counter` keeps `this`, or the `Counter` that an inner object around
  the code keeps. Elsewhere, write `outer.new Step(1)`. `outer` must be a variable, a field
  or `this`, so that there is an object to keep.
- Objects are values, so an inner object refers to the outer object it was created with. That
  object must still exist when the inner object uses it, as a variable or a component does.
- When an outer object is copied, the inner objects in its fields are copied too, and the
  copies refer to the new outer object. That includes inner objects in lists, maps and
  `Optional`s.
- An inner class can extend another inner class of the same outer class. It can't be a
  component or an entity, be declared in a generic class, or be extended by an anonymous
  class or by a class of another outer class.
- Inner classes can be nested: `Building.Floor.Room` can use the fields of its `Floor` and
  its `Building`.

### Anonymous classes

An anonymous class extends a class or implements an interface where it is created:

```java
Comparator<String> byLength = new Comparator<String>() {
    @Override
    public Int compare(String a, String b) { return a.length() - b.length(); }
};
```

It can use the locals around it, which must be effectively final (it keeps copies), and the
fields and methods of the object that creates it. It has no constructor: its arguments go to
its superclass's constructor. It cannot have static members, and cannot be created inside a
generic class or use a local whose type is a type parameter; use a lambda there.

## Inheritance and interfaces

A class has one superclass and any number of interfaces. Only exception classes can have
[several superclasses](#several-superclasses). Interfaces can have abstract,
`default`, `static` and `private` methods, and constants.

```java
interface Shape {
    Double area();

    default String describe() {
        return "a shape of area " + area();
    }
}

abstract class Named {
    protected String name;

    Named(String name) {
        this.name = name;
    }
}

class Square extends Named implements Shape {
    Double side;

    Square(Double side) {
        super("square");
        this.side = side;
    }

    @Override
    public Double area() {
        return side * side;
    }

    @Override
    public String describe() {
        return name + " of area " + area();
    }
}
```

Overriding, `super`, `final`, `@Override` and the order of construction follow Java. A
variable of type `Shape` can hold a `Square`, and copying the variable copies the whole
`Square`. `Shape.super.describe()` calls the default method that `describe()` overrides.

You can't extend a library class, except for the exception classes. Implementing a library interface such as `Comparable<T>` is
fine.

## `Object`, `instanceof` and casts

Every value converts to `Object`, builtins included. Use a pattern or a cast to get it back:

```java
Object value = 42;
if (value instanceof Int n && n > 10) {
    log.info("big number {}", n);
}
Int same = (Int) value;
```

A cast to the wrong type raises `ClassCastException`. Casts and tests that can never succeed
are compile errors.

`X.class` gives a `Class<X>` with `getName()` and `getSimpleName()`. It works for your own
classes only.

## Generics

Classes, interfaces and methods can have type parameters, with bounds:

```java
class Box<T> {
    private T value;

    Box(T value) {
        this.value = value;
    }

    T get() {
        return value;
    }

    <R> Box<R> map(Function<T, R> f) {
        return new Box<>(f.apply(value));
    }
}

class Lists {
    static <T extends Comparable<T>> T max(List<T> items) {
        T best = items.get(0);
        for (T item : items) {
            if (item.compareTo(best) > 0) {
                best = item;
            }
        }
        return best;
    }
}
```

- Type arguments are required, except that `new Box<>(x)` infers them.
- `List<Square>` is not a `List<Shape>`, as in Java.
- Inference doesn't look for a common supertype, so `List<Object> l = List.of(1, "a")` is an
  error. Create the list first, then add to it:

```java
List<Object> mixed = new List<>();
mixed.add(1);
mixed.add("a");
```

## Lambdas

A lambda or method reference can be used wherever an interface with exactly one abstract
method is expected: one of yours, or one from
[`coil.util.function`](standard-library.md#functional-interfaces).

```java
Function<Int, Int> square = x -> x * x;
BiFunction<Int, Int, Int> add = (a, b) -> a + b;
Supplier<List<String>> fresh = List::new;
Function<String, Int> length = String::length;

List<String> names = List.of("robert", "ann");
names.sort((a, b) -> a.length() - b.length());
log.info("{} {} {}", square.apply(4), add.apply(1, 2), names);     // 16 3 [ann, robert]
```

- Locals that a lambda uses must never be reassigned, as in Java.
- A lambda gets its own **copy** of those locals, so it can't add to a list outside it.
- `this` in a lambda is the object that created it, so a lambda can change that object's
  fields. Don't keep such a lambda after its object is gone or has been copied. The compiler
  rejects storing one in a field from a field initializer or constructor.

## Exceptions

`throw`, `try`/`catch`, `throws` and your own exception classes work as in Java:

```java
class OutOfStockException extends Exception {
    private final String item;

    public OutOfStockException(String item) {
        super("out of stock: " + item);
        this.item = item;
    }

    public String getItem() {
        return item;
    }
}

class Warehouse {
    Map<String, Int> stock = Map.of("pen", 2);

    void take(String item) throws OutOfStockException {
        Int left = stock.getOrDefault(item, 0);
        if (left == 0) {
            throw new OutOfStockException(item);
        }
        stock.put(item, left - 1);
    }
}
```

```java
Warehouse warehouse = new Warehouse();
try {
    warehouse.take("ink");
} catch (OutOfStockException e) {
    log.info("{} / {}", e.getItem(), e.getMessage());       // ink / out of stock: ink
} catch (IllegalStateException | IllegalArgumentException e) {
    log.error("cannot take it: {}", e);
}
```

The clauses are tried in order, and the first one that fits runs. The variable holds a copy of
the exception, which keeps its class even when it is caught or thrown as one of its
superclasses. `throw e;` in a clause passes it on.

**There is no `finally`.** Write the code after the `try` statement instead.

### The exception classes

These need no import:

```
Throwable
├── Error
│   ├── AssertionError
│   └── VirtualMachineError
│       ├── InternalError
│       └── OutOfMemoryError
└── Exception
    ├── IOException
    │   └── FileNotFoundException
    ├── ClassNotFoundException, InterruptedException, SQLException, TimeoutException
    ├── MethodArgumentNotValidException
    ├── ServletException
    │   └── MissingServletRequestParameterException, MissingRequestHeaderException,
    │       HttpRequestMethodNotSupportedException, NoHandlerFoundException
    └── RuntimeException
        ├── ArithmeticException, ClassCastException, ConcurrentModificationException,
        │   IllegalStateException, NoSuchElementException, NullPointerException,
        │   UnsupportedOperationException
        ├── IllegalArgumentException
        │   ├── NumberFormatException, MethodArgumentTypeMismatchException, InvalidParameterException
        │   └── IllegalFormatException and its subclasses
        ├── IndexOutOfBoundsException
        │   └── StringIndexOutOfBoundsException
        ├── DateTimeException
        │   └── DateTimeParseException, UnsupportedTemporalTypeException
        ├── BeansException and its subclasses
        ├── GeneralSecurityException
        │   └── DecapsulateException, InvalidAlgorithmParameterException, InvalidKeyException,
        │       InvalidKeySpecException, NoSuchAlgorithmException, SignatureException
        ├── ParseException
        ├── JwtException
        │   ├── JwtEncodingException
        │   └── BadJwtException
        │       └── JwtValidationException
        ├── AuthenticationException
        │   ├── BadCredentialsException, UsernameNotFoundException,
        │   │   InsufficientAuthenticationException, AuthenticationCredentialsNotFoundException,
        │   │   ProviderNotFoundException
        │   ├── AuthenticationServiceException
        │   │   └── InternalAuthenticationServiceException
        │   ├── AccountStatusException
        │   │   └── DisabledException, LockedException, AccountExpiredException,
        │   │       CredentialsExpiredException
        │   └── OAuth2AuthenticationException
        │       └── InvalidBearerTokenException
        ├── AccessDeniedException
        │   ├── AuthorizationDeniedException
        │   └── CsrfException
        │       └── InvalidCsrfTokenException, MissingCsrfTokenException
        ├── ValidationException
        │   └── ConstraintViolationException
        ├── HttpMessageNotReadableException, HandlerMethodValidationException,
        │   ResponseStatusException
        └── WebServerException
            └── PortInUseException
```

Most have the constructors `()`, `(message)`, `(message, cause)` and `(cause)`. The validation
exceptions have only `(message)`, and `ResponseStatusException` has `(status)`, `(status, reason)`
and `(status, reason, cause)`. As in Java, a
subclass doesn't inherit them.

| Method of `Throwable` | |
| --- | --- |
| `getMessage()` | The message, or `null` |
| `getCause()` | The exception that led to this one, or `null` |
| `toString()` | The class and the message: `shop.OutOfStockException: out of stock: ink` |
| `printStackTrace()` | Prints that to standard error, followed by a `Caused by:` line for each cause. There is no list of calls |

`catch (Throwable e)` catches all of them, including every [runtime error](#runtime-errors).
A stack overflow can't be caught: it ends the program.

### Checked exceptions

An `Exception` that isn't a `RuntimeException` is checked. A method that can throw one must
catch it or declare it with `throws`, and the compiler reports every place that does neither:

```
error: unhandled exception 'shop.OutOfStockException', thrown by 'take(String)'; catch it, or declare it with 'throws' on the method
```

The rest is Java's too:

- An overriding method can't declare a checked exception that the method it overrides doesn't.
- A lambda can throw only what its interface's method declares. The interfaces in
  `coil.util.function` declare nothing.
- A clause for a checked exception that the `try` block can't throw is an error.
- `catch (Exception e) { throw e; }` needs `throws` only for what the `try` block can throw.

### Throwing other values

You can also throw an `Int`, `Float`, `Double`, `Boolean`, `Char` or `String`, as in C++:

```java
try {
    throw 404;
} catch (Int code) {
    log.info("code {}", code);      // code 404
}
```

- The type must match exactly: `catch (Double e)` doesn't catch an `Int`.
- They are never checked, and can't be declared with `throws`.
- They aren't `Throwable`s, so `catch (Throwable e)` lets them through. `catch (Object e)`
  catches everything.

### Several superclasses

An exception class can extend several exception classes, and is caught as any of them:

```java
class ShopException extends RuntimeException {
    public ShopException(String message) {
        super(message);
    }
}

class HttpException extends RuntimeException {
    protected Int status;

    public HttpException(Int status) {
        super("HTTP " + status);
        this.status = status;
    }

    public Int getStatus() {
        return status;
    }
}

class NoSuchOrder extends ShopException, HttpException {
    public NoSuchOrder(Int id) {
        super("no order " + id);
        HttpException.super(404);
    }
}
```

```java
try {
    throw new NoSuchOrder(7);
} catch (HttpException e) {
    log.info("{} {}", e.getStatus(), e.getMessage());       // 404 no order 7
}
```

- `super(...)` calls the constructor of the first superclass, and `Name.super(...)` that of
  another. The calls come first in the constructor. A superclass you don't call gets its
  no-argument constructor afterwards.
- What the superclasses have in common exists once, as with C++'s virtual inheritance. The
  first constructor call to reach it sets it up, and later ones leave it alone. That is why
  the message above is `no order 7` and not `HTTP 404`.
- If two superclasses have a method with the same signature, the class must override it.
  `Name.super.method()` calls a particular one. Two non-private fields with the same name are
  an error.

## Runtime errors

When something goes wrong at run time, Coil throws the exception Java would. Your code can
catch it like any other. If nothing catches an exception:

- In a web handler, the client gets a `500` and the server keeps running.
- In `main` or at startup, the program ends with exit code 1:

```
Exception in main: NullPointerException: 'lookup("unknown")' is null
```

| Exception | Common cause |
| --- | --- |
| `NullPointerException` | Using `null` as a value |
| `ArithmeticException` | Dividing an `Int` by zero |
| `IndexOutOfBoundsException` | `list.get(i)` past the end |
| `ArrayIndexOutOfBoundsException` | `a[i]` past the end of an array |
| `NegativeArraySizeException` | `new Int[n]` with `n < 0` |
| `ClassCastException` | A cast to the wrong type |
| `NumberFormatException` | `Int.parseInt("abc")` |
| `DateTimeParseException` | `Date.parse("tomorrow")` |
| `ConcurrentModificationException` | Changing a collection while looping over it |
| `IllegalArgumentException` | An invalid argument to a library method |

## Not supported yet

- Local classes, and bodies on enum constants
- Patterns in `switch` cases, and `case null`
- Several variables in one declaration (`Int a = 1, b;`)
- Wildcards, raw types, explicit type arguments on a call (`Lists.<Int>max(...)`)
- Static fields in generic classes, and generic methods that are abstract or that override
- Streams, `Function.andThen`, `Comparator.comparing`
- `synchronized` blocks, and classes for threads, such as `Thread` and `ExecutorService`. See
  [asynchronous methods](applications.md#asynchronous-methods) and [timers](applications.md#timers)
