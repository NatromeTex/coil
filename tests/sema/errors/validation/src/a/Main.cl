entry a.Main;

import coil.boot.Application;
import coil.boot.Component;
import coil.http.HttpStatus;
import coil.util.List;
import coil.validation.AssertTrue;
import coil.validation.BindingResult;
import coil.validation.DecimalMin;
import coil.validation.Digits;
import coil.validation.Email;
import coil.validation.Min;
import coil.validation.NotBlank;
import coil.validation.NotNull;
import coil.validation.Past;
import coil.validation.Pattern;
import coil.validation.Size;
import coil.validation.Valid;
import coil.validation.Validated;
import coil.web.ExceptionHandler;
import coil.web.RequestBody;
import coil.web.RequestParam;
import coil.web.ResponseStatus;
import coil.web.RestController;
import coil.web.httpMethod.Get;
import coil.web.httpMethod.Post;

@Application
public class Main {
    void main() {}
}

@NotNull
class Item {
    @NotBlank Int a;
    @Size(min = 3, max = 2) String b;
    @Size(least = 3) String c;
    @Min Int d;
    @Min("1") Int e;
    @DecimalMin("x") Double f;
    @Digits(integer = 2) Double g;
    @Pattern String h;
    @Pattern(regexp = "[a-") String i;
    @Pattern(regexp = "(a)\\1") String j;
    @Past String k;
    @Email List<String> l;
    @AssertTrue Int m;
    @NotNull static Int n = 1;
    @NotNull(message = 5) Int o;
    @Valid(1) Item2 p;
    @NotNull public Int size() { return 1; }
    @NotNull public Int getSize(Int x) { return 1; }
}

@Validated
class Item2 {}

@Component
class Unchecked {
    public void run(@NotNull Int a) {}
}

@ResponseStatus(HttpStatus.NOT_FOUND)
class NotAnException {}

@ResponseStatus("404")
class Missing extends RuntimeException {}

@Component
class Plain {
    @ExceptionHandler(Missing.class)
    public String no() { return ""; }
}

@RestController
class Ctrl {
    @ExceptionHandler
    public String none() { return ""; }
    @ExceptionHandler(Item.class)
    public String item() { return ""; }
    @ExceptionHandler(Missing.class)
    public String first() { return ""; }
    @ExceptionHandler({Missing.class, IllegalStateException.class})
    public String second() { return ""; }
    @ExceptionHandler(ArithmeticException.class)
    public String narrow(Missing e) { return ""; }
    @ExceptionHandler
    public String extra(IllegalArgumentException e, String text) { return ""; }
    @ResponseStatus(HttpStatus.OK)
    public String status() { return ""; }
    @Get("/a") @ResponseStatus(7)
    public String seven() { return ""; }
    @Post("/b")
    public String binding(@RequestBody Item i, BindingResult r) { return ""; }
    @Get("/c")
    public String blank(@RequestParam @NotBlank Int n) { return ""; }
}
