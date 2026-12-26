module t;

import coil.boot.Autowired;
import coil.http.HttpStatus;
import coil.util.List;
import coil.util.Map;
import coil.validation.BindingResult;
import coil.validation.ConstraintViolation;
import coil.validation.FieldError;
import coil.validation.Max;
import coil.validation.Min;
import coil.validation.NotEmpty;
import coil.validation.Size;
import coil.validation.Valid;
import coil.web.ExceptionHandler;
import coil.web.PathVariable;
import coil.web.RequestBody;
import coil.web.RequestParam;
import coil.web.ResponseStatus;
import coil.web.RestController;
import coil.web.httpMethod.Get;
import coil.web.httpMethod.Post;

@RestController
public class Api {
    @Autowired
    private Service service;

    @Post("/signup")
    public String signUp(@Valid @RequestBody SignUp s) { return "welcome " + s.getName(); }

    @Post("/unchecked")
    public String unchecked(@RequestBody SignUp s) { return "hello " + s.getName(); }

    @Post("/binding")
    public List<FieldError> binding(@Valid @RequestBody Address a, BindingResult result) {
        return result.getFieldErrors();
    }

    @Post("/list")
    public Int list(@RequestBody @Valid @Size(max = 2) List<Address> all) { return all.size(); }

    @Get("/page/{n}")
    public Int page(@PathVariable @Min(1) Int n, @RequestParam(defaultValue = "10") @Max(100) Int size) {
        return n * size;
    }

    @Get("/greet")
    public String greet(@RequestParam(defaultValue = "") String name, @RequestParam(defaultValue = "Dr") String title) {
        return service.greet(name, title);
    }

    @Get("/move")
    public String move() { return service.move(new Address("", "1")); }

    @ExceptionHandler(ConstraintViolationException.class)
    @ResponseStatus(HttpStatus.UNPROCESSABLE_ENTITY)
    public Map<String, String> violated(ConstraintViolationException e) {
        Map<String, String> m = new Map<String, String>();
        for (ConstraintViolation v : e.getConstraintViolations()) {
            m.put(v.getPropertyPath(), v.getMessage() + " (" + v.getInvalidValue() + ")");
        }
        return m;
    }
}
