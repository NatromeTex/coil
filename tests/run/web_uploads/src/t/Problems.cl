module t;

import coil.web.ExceptionHandler;
import coil.web.ResponseStatus;
import coil.web.RestControllerAdvice;

// Errors of the body as a whole come before the handler method: only advice sees them.
@RestControllerAdvice
public class Problems {
    @ExceptionHandler(MaxUploadSizeExceededException.class)
    @ResponseStatus(413)
    public String tooLarge(MaxUploadSizeExceededException e) {
        return "too large: " + e.getMessage();
    }

    @ExceptionHandler(MultipartException.class)
    @ResponseStatus(400)
    public String multipart(MultipartException e) {
        return "multipart: " + e.getMessage();
    }
}
