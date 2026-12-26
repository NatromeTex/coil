module t;

import coil.http.HttpStatus;
import coil.util.Map;
import coil.validation.FieldError;
import coil.validation.Min;
import coil.validation.Valid;
import coil.web.ExceptionHandler;
import coil.web.RequestBody;
import coil.web.RequestParam;
import coil.web.ResponseStatus;
import coil.web.RestController;
import coil.web.httpMethod.Get;
import coil.web.httpMethod.Post;

@RestController
public class Handled {
    @Post("/handled")
    public String signUp(@Valid @RequestBody SignUp s) { return "welcome " + s.getName(); }
    @Get("/handled")
    public Int number(@RequestParam @Min(5) Int n) { return n; }

    @ExceptionHandler(MethodArgumentNotValidException.class)
    @ResponseStatus(HttpStatus.BAD_REQUEST)
    public Map<String, String> invalid(MethodArgumentNotValidException e) {
        Map<String, String> errors = new Map<String, String>();
        for (FieldError f : e.getBindingResult().getFieldErrors()) {
            errors.put(f.getField(), f.getDefaultMessage());
        }
        return errors;
    }

    @ExceptionHandler
    @ResponseStatus(HttpStatus.BAD_REQUEST)
    public String parameter(HandlerMethodValidationException e) {
        return e.getAllErrors().get(0).getDefaultMessage();
    }
}
