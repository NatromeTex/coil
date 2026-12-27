module t;

import coil.lang.NoResourceFoundException;
import coil.web.ExceptionHandler;
import coil.web.ResponseStatus;
import coil.web.RestControllerAdvice;
import coil.http.HttpStatus;

@RestControllerAdvice
public class Missing {
    @ExceptionHandler(NoResourceFoundException.class)
    @ResponseStatus(HttpStatus.NOT_FOUND)
    public String missing(NoResourceFoundException e) {
        return e.getMessage();
    }
}
