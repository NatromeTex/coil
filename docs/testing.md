# Testing

Tests live in `test/`, beside `src/`. `coil test` compiles them together with your program and
runs them. Assertions are JUnit's, mocks are Mockito's and HTTP requests are made with Spring's
`RestTestClient`. All of it is in the package `coil.test`, which only files under `test/` can
import.

- [A first test](#a-first-test)
- [Running tests](#running-tests)
- [Test classes](#test-classes)
- [Assertions](#assertions)
- [Mocks](#mocks)
- [Testing the application](#testing-the-application)
- [HTTP requests](#http-requests)
- [Not available](#not-available)

## A first test

A test's package is the directory it is in, as in `src/`. Give it the package of the class that it
tests: it can then use that class even if it isn't public.

```java
// src/shop/Prices.cl
module shop;

public class Prices {
    public Double withTax(Double price) {
        if (price < 0.0) {
            throw new IllegalArgumentException("price is negative");
        }
        return price * 1.25;
    }
}
```

```java
// test/shop/PricesTest.cl
module shop;

import coil.test.Assertions;
import coil.test.Test;

class PricesTest {
    private Prices prices = new Prices();

    @Test
    void addsTax() {
        Assertions.assertEquals(12.5, prices.withTax(10.0));
    }

    @Test
    void refusesNegativePrices() {
        IllegalArgumentException e = Assertions.assertThrows(IllegalArgumentException.class,
            () -> prices.withTax(-1.0));
        Assertions.assertEquals("price is negative", e.getMessage());
    }
}
```

```
$ coil test
shop.PricesTest
  ok    addsTax (0 ms)
  ok    refusesNegativePrices (0 ms)

2 tests: 2 passed, 0 failed, 0 skipped (0 ms)
```

A failed test says why, and which line of the test it was at:

```
  FAIL  addsTax (0 ms)
        expected: <12.0> but was: <12.5>
        at test/shop/PricesTest.cl:12
```

## Running tests

| Command | Runs |
| --- | --- |
| `coil test [dir]` | All tests |
| `coil test [dir] --tests PricesTest` | Those whose name contains the text. A name is `shop.PricesTest.addsTax` |

`coil test` exits with 0 if all tests passed, and 1 if one failed, no test was found or the project
doesn't compile. `coil check` also checks the tests. `coil build` and `coil run` ignore `test/`.

Test classes run in alphabetical order, their tests in the order they are written, one at a time.

## Test classes

Any class with a `@Test` method is a test class. It needs a constructor without parameters, unless
it is a [`@CoilBootTest`](#testing-the-application). Each test gets a new object.

| Annotation | On | |
| --- | --- | --- |
| `@Test` | A method | A test |
| `@BeforeEach`, `@AfterEach` | A method | Runs before or after each test. `@AfterEach` also runs if the test failed |
| `@BeforeAll`, `@AfterAll` | A static method | Runs once, before the first or after the last test of the class |
| `@DisplayName("...")` | A class or a test | The name to print |
| `@Disabled`, `@Disabled("why")` | A class or a test | Skips it |

These methods return `void`, have no parameters and are not private. They may declare `throws`.
A test class can extend another, also an abstract one: it runs the inherited methods too, those of
the superclass first, and last for `@AfterEach`.

## Assertions

Java's `import static` doesn't exist in Coil, so write `Assertions.` in front. Except where the
table says otherwise, a `String` as the last argument is put before the message of a failure.

| Method | Passes if |
| --- | --- |
| `assertEquals(expected, actual)`, `assertNotEquals` | They are `equals`, or not. Numbers of different types are compared by value |
| `assertEquals(expected, actual, delta)` | Two numbers differ by `delta` at most |
| `assertArrayEquals(expected, actual)` | The arrays have equal elements. No message |
| `assertTrue(condition)`, `assertFalse(condition)` | |
| `assertNull(value)`, `assertNotNull(value)` | |
| `assertInstanceOf(Type.class, value)` | The value is a `Type`. Returns it as one. No message |
| `assertThrows(Type.class, () -> ...)` | The lambda throws a `Type`. Returns the exception |
| `assertDoesNotThrow(() -> ...)` | |
| `assertAll(() -> ..., () -> ...)` | None of the lambdas fails. All run. No message |
| `fail()`, `fail(message)` | Never |

As objects are copied, there is no `assertSame`. And as a lambda has copies of the local variables
around it, `assertThrows` can't change them. Fields it can change.

## Mocks

`Mockito.mock(Type.class)` makes an object whose methods do nothing: they return `null`, `0`,
`false` or an empty collection or `Optional`. It remembers its calls, and answers as you tell it to.

```java
// src/shop/Mailer.cl
module shop;

public interface Mailer {
    Boolean send(String to, String text);
}
```

```java
// src/shop/Shop.cl
module shop;

public class Shop {
    private final Mailer mailer;

    public Shop(Mailer mailer) {
        this.mailer = mailer;
    }

    public String order(String customer) {
        return mailer.send(customer, "Thank you!") ? "sent" : "not sent";
    }
}
```

```java
// test/shop/ShopTest.cl
module shop;

import coil.test.Assertions;
import coil.test.Mockito;
import coil.test.Test;

class ShopTest {
    private Mailer mailer = Mockito.mock(Mailer.class);
    private Shop shop = new Shop(mailer);

    @Test
    void sendsMail() {
        Mockito.when(mailer.send(Mockito.eq("ada@example.org"), Mockito.anyString())).thenReturn(true);

        Assertions.assertEquals("sent", shop.order("ada@example.org"));
        Assertions.assertEquals("not sent", shop.order("bob@example.org"));

        Mockito.verify(mailer).send("ada@example.org", "Thank you!");
        Mockito.verify(mailer, Mockito.times(2)).send(Mockito.any(), Mockito.any());
        Mockito.verifyNoMoreInteractions(mailer);
    }
}
```

You can mock the interfaces, abstract classes and classes of your project, also
[repositories](database.md#repositories), but no enums, records, exceptions, generic or inner
classes, and no classes of Coil's library. Copies of a mock are the same mock.

| To | Write |
| --- | --- |
| Return a value | `Mockito.when(mock.find(1)).thenReturn(item)`. Several values are returned one after another |
| Throw | `.thenThrow(new IllegalStateException("no"))` |
| Compute the answer | `.thenAnswer(call -> call.getArgument(0))` |
| The same for a `void` method | `Mockito.doThrow(e).when(mock).refresh()`; also `doNothing()`, `doReturn(value)` and `doAnswer(...)` |
| Check that a method was called | `Mockito.verify(mock).find(1)` |
| Check how often | `Mockito.verify(mock, Mockito.times(2)).find(1)`; also `never()`, `atLeastOnce()`, `atLeast(n)`, `atMost(n)` |
| Check that nothing else was called | `Mockito.verifyNoMoreInteractions(mock)`, `verifyNoInteractions(mock)` |
| Forget calls and answers | `Mockito.reset(mock)` |

**Arguments** are compared with `equals`. Objects of a class without one are compared field by
field, unlike in Java, where only the same object would do.

Instead of values you can give matchers. If one argument is a matcher, all must be:
`any()`, `any(Type.class)`, `anyInt()`, `anyDouble()`, `anyFloat()`, `anyBoolean()`, `anyChar()`,
`anyString()`, `isNull()`, `notNull()`, `eq(value)`, `startsWith(text)`, `endsWith(text)`,
`contains(text)` and `argThat(Type.class, x -> ...)`, which takes the type because Coil can't infer
it. They are methods of `Mockito` and of `ArgumentMatchers`. Where a method is overloaded, `any()`
may be ambiguous: use `any(Type.class)`.

An `ArgumentCaptor` gets the argument itself:

```java
ArgumentCaptor<String> text = ArgumentCaptor.forClass(String.class);
Mockito.verify(mailer).send(Mockito.any(), text.capture());
Assertions.assertEquals("Thank you!", text.getValue());
```

Static and generic methods of a mocked class, and its `equals`, `hashCode` and `toString`, are the
real ones.

## Testing the application

`@CoilBootTest` starts your application for the tests of a class, and injects its components into
the class:

```java
// test/shop/OrderApiTest.cl
module shop;

import coil.boot.Autowired;
import coil.test.CoilBootTest;
import coil.test.MockBean;
import coil.test.Mockito;
import coil.test.RestTestClient;
import coil.test.Test;

@CoilBootTest(properties = "shop.currency=USD")
class OrderApiTest {
    @Autowired
    private RestTestClient client;
    @MockBean
    private Stock stock;

    @Test
    void ordersWhatIsInStock() {
        Mockito.when(stock.count("tea")).thenReturn(3);

        client.get().uri("/orders/{item}", "tea").exchange()
            .expectStatus().isOk()
            .expectBody(String.class).isEqualTo("tea ordered, in USD");
        client.get().uri("/orders/{item}", "ink").exchange()
            .expectStatus().isNotFound();
    }
}
```

| | |
| --- | --- |
| `@CoilBootTest(properties = {"a.b=1", "c=2"})` | Settings for these tests. They win over all others |
| `@CoilBootTest(args = "--a.b=1")` | Command-line arguments |
| `@CoilBootTest(classes = ShopApp.class)` | The application to start. Without it, the one in the test's package or the nearest package around it |
| `@ActiveProfiles("test")` | The active [profiles](applications.md#profiles). With `application-test.toml` tests can have settings of their own, such as another database |
| `@Autowired`, `@Qualifier`, `@Value` | As in a component, on fields; a constructor with parameters is injected too |
| `@MockBean` | Injects a mock and puts it in place of that bean in the whole application. It is reset after each test |

- **`main` doesn't run**, only the application that it would start.
- **The web server listens on a free port of `127.0.0.1`**, unless `properties` says otherwise.
- **An application is started once** for all test classes with the same settings, profiles,
  arguments and mocks. They share its components and its database, so leave both as they were.
  All are closed at the end.
- Components in `test/` are part of the application, if they are in its packages.
- [Scheduled methods](applications.md#scheduled-methods) run as usual.

### Rolling back

With `@Transactional` on a test, or on a `@CoilBootTest` class for all its tests, everything the test does in the database is rolled back
at its end, along with what `@BeforeEach` and `@AfterEach` did:

```java
@Test
@Transactional
void savesOrders() {
    orders.save(new Order("tea"));
    Assertions.assertEquals(1, orders.count());
}
```

This is for tests that call components directly. A request that you make with `RestTestClient` is
handled by another thread with its own transaction, which is committed.

## HTTP requests

`RestTestClient` sends requests to the application's web server:

```java
Order added = client.post().uri("/orders").body(new Order("tea")).exchange()
    .expectStatus().isCreated()
    .expectHeader().contentType("application/json")
    .expectBody(Order.class).returnResult().getResponseBody();

client.get().uri("/orders/{id}", added.getId()).exchange()
    .expectBody()
    .jsonPath("$.item").isEqualTo("tea")
    .jsonPath("$.lines[0].count").isEqualTo(1)
    .jsonPath("$.error").doesNotExist();
```

| Part | Methods |
| --- | --- |
| Request | `get()`, `head()`, `post()`, `put()`, `patch()`, `delete()`, `options()`, then `uri(path, values...)`, `header(name, values...)`, `accept`, `contentType`, `cookie(name, value)`, `basicAuth(user, password)`, `body(object)`, `exchange()` |
| `expectStatus()` | `isEqualTo(404)`, `isOk()`, `isCreated()`, `isAccepted()`, `isNoContent()`, `isBadRequest()`, `isUnauthorized()`, `isForbidden()`, `isNotFound()`, `is2xxSuccessful()` to `is5xxServerError()` |
| `expectHeader()` | `valueEquals(name, value)`, `exists(name)`, `doesNotExist(name)`, `contentType(type)` |
| `expectBody(Type.class)`, `expectBodyList(Type.class)` | `isEqualTo(value)`, `returnResult()` |
| `expectBody()` | `isEmpty()`, `json(text)`, `json(text, true)`, `jsonPath(path)`, `returnResult()` |
| `jsonPath(path)` | `isEqualTo(value)`, `exists()`, `doesNotExist()`, `isArray()`, `isEmpty()`, `isNotEmpty()`, `hasSize(n)` |
| `returnResult()` | `getStatus()`, `getResponseHeader(name)`, `getResponseBody()` |

- Redirects are not followed, and cookies are not kept: send them with `cookie`.
- `json(text)` ignores additional properties and the order of arrays. With `true` it doesn't.
- A `jsonPath` has names and indexes only, as in `$.lines[0].count` and `$['a b']`.

## Not available

`@SpyBean` and `Mockito.spy`, `@Mock` and `@InjectMocks`, `inOrder`, static mocks, `@Nested`,
`@ParameterizedTest`, `@RepeatedTest`, `@Order`, `@Timeout`, `@Tag`, assumptions, AssertJ, `MockMvc`,
`@WebMvcTest` and `@DataJpaTest`, `@TestConfiguration`, `@Sql`, `@DirtiesContext`.
