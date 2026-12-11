# Phase 6 — The Java Language Core: Hierarchies, Generics & Lambdas

**Status: 6a–6c complete (2026-12-08).**

**Goal.** Coil gets the parts of Java that Spring code is built from and that Phase 7
needs: interfaces and inheritance (repository types, `DataSource`), `Object` with
`instanceof` and casts (untyped rows), user generics (`CrudRepository<T, ID>`), and
lambdas (`RowMapper<T>`, callbacks).

**Ground rules.** As in Phases 3–5: undecided questions follow Java. Recorded Coil
decisions override that and are listed at the end.

| Step | What |
| --- | --- |
| 6a | Interfaces, `extends`/`implements`, abstract classes, `super`, `protected`, `@Override`, `Object`, `instanceof`, casts |
| 6b | User generic classes, interfaces and methods, with bounds |
| 6c | Lambdas, functional interfaces, method references, lambda-taking library methods |

## 6a. Hierarchies, `Object`, `instanceof` and casts

| Feature | Java behaviour, as it applies to Coil |
| --- | --- |
| `interface` | Abstract methods (`;` body), `default` methods, `static` and `private` methods with bodies. Fields are constants (`public static final`). Methods are `public` unless `private`. `extends` lists superinterfaces. A body without `default`/`static`/`private` is an error that says so. |
| `extends` / `implements` | One superclass, any number of interfaces. Errors: extending an interface, a final class, a library class or itself; implementing a class; a repeated interface; cyclic inheritance (`cyclic inheritance involving 'a.B'`). `extends Object` is allowed. |
| `abstract` | Abstract classes cannot be instantiated (`'a.Shape' is abstract; cannot be instantiated`, and `is an interface` for interfaces). A concrete class must implement every inherited abstract method: `class 'a.Dog' must be declared abstract or implement 'sound()' of 'a.Animal'`. Abstract methods have no body and cannot be `static`, `private` or `final`. Abstract classes and interfaces cannot be components. |
| Overriding | Same name and parameter types (after type arguments are substituted). Checked as in Java: no overriding `final` methods, no weaker access, a compatible return type (covariant returns allowed), no static method hiding an instance method. A class inheriting the same default from two unrelated interfaces must override it. `private` methods are not overridden. |
| `@Override` | `coil.lang.Override`, visible everywhere. It must override or implement something, which includes `Object`'s `toString()`, `hashCode()` and `equals(Object)`. |
| `super` | `super(...)` must be the first statement of a constructor. Without it, the superclass's no-argument constructor runs; if there is none it is an error. `super.m()` calls the superclass's method without dynamic dispatch, and calling an abstract one is an error. In a class without a superclass, `super.toString()` and friends are `Object`'s. |
| Construction order | Java's: the superclass constructor, then this class's field initializers, then the rest of the constructor body. |
| `protected` | Visible in the same package and in subclasses: `'secret' has protected access in 'a.Vault'`. |
| Dynamic dispatch | Instance methods of hierarchy classes are virtual, including when called through an interface, an abstract class or a type parameter. |
| `Object` | `coil.lang.Object`, visible everywhere. Every value converts to it: builtins, Strings, collections and project objects. It has `toString()`, `hashCode()` and `equals(Object)`, which act on the value inside. `==` on Objects is identity for objects and value equality for builtins and Strings (Java's boxed caches aside). |
| `equals(Object)` | The implicit `equals` of every class is now `equals(Object)` (identity). A class may declare its own `equals(Object)`; collections, `Map` keys and `Object.equals` use it. The older `Boolean equals(C)` form still works for classes outside hierarchies. |
| `instanceof` | `x instanceof T` is false for null. Testing types that can never match is an error (`incompatible types: 'Int' cannot be a 'String'`). A pattern `x instanceof T t` binds `t` where the test is known to hold: the `if` branch, the right side of `&&`, the `else` of a negated test, after an `if (!(x instanceof T t)) return;`, and `while` bodies. Pattern variables cannot shadow locals. |
| Casts | `(T) x` between reference types checks at run time and throws `ClassCastException: class String cannot be cast to class a.Rect`. A null stays null. Casts that can never succeed are compile errors (`cannot cast 'h.Sealed' to 'h.Shape'`: a final class that does not implement the interface). Numeric casts follow Java: `(Int) 3.99` is 3, doubles saturate at `Int`'s range, NaN becomes 0, and `(Char) 66` is `B`. A cast used as a receiver (`((Polygon) o).perimeter()`) acts on the object itself. |
| Parsing | `(Type) x` is a cast when `)` is followed by a name, literal, `(`, `!`, `this`, `new`, `super`, `null`, `true` or `false`. `(T) -x` is a cast only for builtin type names, so `(a) - b` stays a subtraction. |

**As built.**
- Lexer: keywords `interface abstract extends implements super instanceof default`,
  and the tokens `::`, `->` and `&`.
- **Hierarchy classes** are classes with a supertype or a subtype, plus interfaces.
  In C++ they derive `public virtual ::coil::Poly`, which has `coil_clone`, `coil_obj`
  (identity), `coil_class_name`, `coil_str`, `coil_hash` and `coil_equals`. Interfaces
  become `class I : public virtual ::coil::Poly`, root classes `class R : public
  ::coil::Object, public virtual ::coil::Poly, public virtual I...`, and subclasses
  `class D : public R, public virtual I2...`.
- **Poly types** are interfaces, abstract classes and classes with subclasses. Values
  of these types live on the heap and are cloned on copy: `Nullable<T, true>`, chosen
  through a `coil::is_poly<T>` specialization emitted after the forward declarations.
  Leaf classes stay inline, as in Phase 3. A field of a poly type does not count as
  containment, so recursive structures through an interface are allowed.
- **Method names.** Methods of hierarchy classes get program-wide C++ names per method
  name (`area_ovl3`), static methods included, so C++ name hiding never applies. An
  override reuses the overridden method's name when its C++ signature is identical.
  Otherwise it gets a new name plus a *bridge*, an inline `override` forwarding the old
  name. Bridges also cover an interface method implemented by an inherited method, and
  library interfaces (`compareTo` → `compareTo_ovl2`).
- `Object` is `::coil::Any` (`runtime/include/coil/lang/any.hpp`). It owns a copy of any
  value with an operations table, and `ObjView` borrows one. `rt::view`, `rt::cast`,
  `rt::cast_ref`, `rt::instance_of`, `rt::instance_match`, `rt::num_cast`, and
  `rt::obj_to_string` / `obj_hash_code` / `obj_equals`. Each project class has
  `coil_equals(const ObjView &)`, virtual in hierarchies.
- Pattern variables are named `t_coilp<N>` in C++ and declared before the statement
  that tests them. In a static field initializer they live in an immediately invoked
  lambda.
- Every class now has `coil_qualified` and `coil_simple`, used by `ClassCastException`
  messages.

## 6b. Generics

| Feature | Java behaviour, as it applies to Coil |
| --- | --- |
| Generic classes and interfaces | `class Box<T>`, `interface Mapper<A, B>`, up to 8 parameters. Type arguments are required (no raw types) and their count is checked: `'a.Box' takes 1 type argument (Box<T>), found 2`. `new Box<>(x)` infers them from the arguments and the target type. |
| Generic methods | `static <T> T first(List<T> xs)` and instance `<R> Box<R> map(...)`. Type arguments are inferred from the arguments, the target type, and lambda results (6c). Explicit `obj.<T>m()` is not supported. |
| Bounds | `<T extends Comparable<T>>`, `<T extends A & B>`. The bound's methods can be called on a `T`. Type arguments outside a bound are errors at the type (`type argument 'a.Holder' is not within the bounds of type parameter 'T' (it must be a 'Comparable<a.Holder>')`) and at a generic method call (`inferred type ...`). The builtins and `String` are `Comparable<themselves>`, as `Integer` and `String` are in Java. |
| Inheritance | `class Named<V> extends Pair<String, V>`, `class Cell<T> implements Link<T>`: inherited members see the subtype's type arguments. Subtyping is invariant (`List<Dog>` is not a `List<Animal>`), as in Java. |
| Static members | Static methods of a generic class cannot use its type parameters (Java's "non-static type variable" rule); they can declare their own. |
| `Object` methods | A `T` (any type parameter) has `toString()`, `hashCode()` and `equals(Object)`. |

**As built.**
- Generic project classes and methods become C++ templates. Class parameters are named
  `coil_tp_T` and method parameters `coil_mp_U`. Calls to generic methods pass their
  type arguments explicitly (`x.template map<::coil::Int>(...)`), so C++ never
  re-infers them.
- Type parameters remember their owner, either a class or a method. Substitution maps
  both, and an inherited member takes its owner's arguments from the receiver
  (`owner_args`).
- Overload resolution infers the owner's parameters (for constructors and static calls)
  separately from the method's own. A method type parameter that only a lambda's
  result determines stays open until the lambda is checked (6c).
- `x.compareTo(y)` on a `T extends Comparable<T>` goes through `rt::comparable_compare`,
  so `T` may be `Int` or `String`.
- A project class implementing `Comparable<T>` sorts naturally with `List.sort()`.
- A generic class's static methods are called through any instantiation
  (`Box<::coil::Any>::m`), since they cannot use the type parameters.

## 6c. Lambdas and method references

| Feature | Java behaviour, as it applies to Coil |
| --- | --- |
| Functional interfaces | Interfaces with exactly one abstract method, project or library. Library: `Runnable` and `Comparable<T>` (`coil.lang`, visible everywhere), `coil.util.Comparator<T>` (`compare`, `reversed()`, `thenComparing(Comparator<T>)`), and in `coil.util.function` `Supplier<T>`, `Consumer<T>`, `BiConsumer<T, U>`, `Function<T, R>`, `BiFunction<T, U, R>` and `Predicate<T>` (`test`, `negate()`). |
| Lambdas | `x -> x + 1`, `(a, b) -> a + b`, `() -> "hi"`, `(String s) -> s.length()`, and block bodies. They need a functional interface target: a declared variable, an assignment, a return, an argument, or a field initializer. Errors: no functional target, wrong arity (`lambda has 2 parameters, but 'apply(T)' takes 1`), a parameter type that differs from the interface's, a result that does not convert, a missing `return`, a value-returning body for a `void` method. |
| Captures | Locals a lambda uses must be effectively final, checked as in Java in both directions. `this` (fields and methods) is available. |
| Method references | `Main::twice` (static), `String::length` (unbound receiver), `this::tag`, `super::m`, `x::m`, `List::new` and `Pair::new`. They are lowered to the equivalent lambda. |
| Inference | `query(rows, (row, i) -> new Person(row, 20 + i))` infers `T = Person` from the lambda's result, and `mapAll(people, Person::getName)` infers `R = String`. |
| Library methods | `List.forEach(Consumer)`, `List.removeIf(Predicate)`, `List.sort(Comparator)` (stable; `null` means natural order), `Set.forEach`, `Set.removeIf`, `Map.forEach(BiConsumer)`. Structural changes made by the callback throw `ConcurrentModificationException`, as `ArrayList` and `HashMap` do. `removeIf` tests every element before removing. |
| Lambdas as objects | A lambda is an `Object`: `instanceof Function<Int, Int>` holds, `equals` is identity, and `toString()` is `pkg.Owner$$Lambda@<hash>`. |

**As built.**
- `runtime/include/coil/util/function.hpp`: the library interfaces (pure virtual,
  methods taking and returning `Nullable` values by value, like generated methods),
  `rt::LambdaBase<I>` (identity, `toString`, `equals`), and an adapter per interface.
  `Function_coil_lambda<T, R>(owner, f)` builds a `Function<T, R>` whose `apply` calls
  the C++ lambda `f`. Codegen emits the same adapter after each project functional
  interface.
- A lambda becomes `I_coil_lambda<args>("pkg.Owner", [=](params) mutable -> R {...})`.
  It captures locals by copy and `this` as a pointer (`coil_self`). Lambdas in static
  initializers capture nothing.
- During overload resolution a lambda argument has a pending type, `TY_LAMBDA`, which
  carries its arity. It is checked against the chosen overload's parameter type, which
  binds any method type parameters its result decides.

**Tests (6a–6c).**

| Test | Covers |
| --- | --- |
| `tests/lexer/keywords.cl`, `operators.cl` | The new keywords, `->`, `::`, `&` |
| `tests/parser/phase6.cl` | Interfaces, type parameters and bounds, `extends`/`implements`, abstract/default methods, `super`, casts, `instanceof` patterns, lambdas, method references |
| `tests/parser/errors/extends.cl`, `interfaces.cl` | Two superclasses, `implements` on an interface, nested classes, field type parameters, a missing method body |
| `tests/sema/errors/hierarchy` | Every 6a rule above, including cross-package `protected` |
| `tests/sema/errors/lambdas` | Bounds, type argument counts, static members of generic classes, generic overrides, every lambda and capture error, method references, the `this` capture rules |
| `tests/run/hierarchy` | Interfaces with defaults and constants, abstract classes, `super`, construction order, overriding and dispatch, `instanceof` patterns and flow scoping, casts and `ClassCastException`, `equals`/`hashCode` in `List` and `Map`, `Object` values, a recursive structure, numeric casts |
| `tests/run/generics` | Generic classes, interfaces and methods; bounds; generic inheritance; `Comparable` sorting; inference |
| `tests/run/lambdas` | Lambda forms, captures, returned lambdas, every kind of method reference, inference from lambda results, `forEach`/`removeIf`/`sort`, `Comparator` combinators, `this` in lambdas, default methods returning lambdas, lambdas as Objects |

The suite also passes with the compiler built with `DEBUG=1` (ASan/UBSan) and the
generated programs built with `COIL_CXXFLAGS='-fsanitize=address,undefined'`.

**Not yet:** explicit type arguments on calls (`Main.<T>m()`), wildcards
(`List<? extends T>`), raw types, generic methods that are abstract or that override,
static fields in generic classes, nested and anonymous classes, enums, `I.super.m()`,
`Function.andThen`/`compose`,
`Comparator.comparing`, `UnaryOperator`/`BinaryOperator`, streams, and JSON of
inherited properties (a subclass is written with the properties it declares).

## Coil-specific rules (override Java)

- **Objects stay values** (Phase 3). Assigning a hierarchy object to a variable of
  a supertype copies it with its class, and `==` after a copy is false. `Object o = x`
  copies too.
- **Lambdas copy what they capture.** A captured object is the lambda's own copy, so
  `out.add(x)` inside a lambda changes the copy, not the local `out`. Collect with a
  loop or into a field.
- **`this` in a lambda is the object where the lambda was created.** Copying the object
  later does not move the lambda, so a lambda that outlives its object, or that is
  stored in an object that is then copied, sees the old one. A lambda that would always
  do this is a compile error: in a field initializer, or stored in a field by a
  constructor (`the object is copied when the constructor returns`).
- **Type arguments are required**, so `instanceof Function` is written
  `instanceof Function<Int, Int>`.
