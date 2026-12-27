#include "coil/prelude.h"

#include <stdlib.h>
#include <string.h>

#include "coil/lexer.h"
#include "coil/parser.h"
#include "coil/source.h"

/* toString() and printStackTrace() have placeholder bodies: codegen writes
 * the real ones (emit_throwable_body), which need the object's class name. */
static const char throwable[] =
    "module coil.lang;\n"
    "import coil.util.List;\n"
    "import coil.util.Map;\n"
    "import coil.http.ResponseEntity;\n"
    "import coil.util.Set;\n"
    "import coil.validation.BindingResult;\n"
    "import coil.validation.ConstraintViolation;\n"
    "import coil.validation.FieldError;\n"
    "public class Throwable {\n"
    "    private String message;\n"
    "    private Throwable cause;\n"
    "    public Throwable() {}\n"
    "    public Throwable(String message) { this.message = message; }\n"
    "    public Throwable(String message, Throwable cause) { this.message = message; this.cause = cause; }\n"
    "    public Throwable(Throwable cause) {\n"
    "        this.cause = cause;\n"
    "        if (cause != null) this.message = cause.toString();\n"
    "    }\n"
    "    public String getMessage() { return message; }\n"
    "    public Throwable getCause() { return cause; }\n"
    "    public String toString() { return null; }\n"
    "    public void printStackTrace() {}\n"
    "}\n";

/* Class and superclass. Every class the runtime throws is here, since a
 * caught runtime error becomes an object of its class. */
static const char *const classes[][2] = {
    {"Exception", "Throwable"},
    {"Error", "Throwable"},
    {"RuntimeException", "Exception"},
    /* errors */
    {"AssertionError", "Error"},
    {"VirtualMachineError", "Error"},
    {"InternalError", "VirtualMachineError"},
    {"OutOfMemoryError", "VirtualMachineError"},
    /* checked */
    {"IOException", "Exception"},
    {"SessionLimitExceededException", "RuntimeException"},
    {"FileNotFoundException", "IOException"},
    {"JsonProcessingException", "IOException"},
    /* java.nio.file's (coil.io) */
    {"FileSystemException", "IOException"},
    {"NoSuchFileException", "FileSystemException"},
    {"FileAlreadyExistsException", "FileSystemException"},
    {"DirectoryNotEmptyException", "FileSystemException"},
    {"NotDirectoryException", "FileSystemException"},
    {"InterruptedException", "Exception"},
    {"TimeoutException", "Exception"},
    {"SQLException", "Exception"},
    {"ParseException", "Exception"},
    {"ClassNotFoundException", "Exception"},
    /* unchecked */
    {"ArithmeticException", "RuntimeException"},
    {"ClassCastException", "RuntimeException"},
    {"ConcurrentModificationException", "RuntimeException"},
    {"IllegalArgumentException", "RuntimeException"},
    {"IllegalStateException", "RuntimeException"},
    {"IndexOutOfBoundsException", "RuntimeException"},
    {"NoSuchElementException", "RuntimeException"},
    {"NullPointerException", "RuntimeException"},
    {"UnsupportedOperationException", "RuntimeException"},
    {"NumberFormatException", "IllegalArgumentException"},
    {"IllegalThreadStateException", "IllegalArgumentException"},
    {"StringIndexOutOfBoundsException", "IndexOutOfBoundsException"},
    {"ArrayIndexOutOfBoundsException", "IndexOutOfBoundsException"},
    {"NegativeArraySizeException", "RuntimeException"},
    {"MatchException", "RuntimeException"},
    /* coil.web's uploads (runtime/include/coil/web/multipart.hpp) */
    {"MultipartException", "RuntimeException"},
    {"MaxUploadSizeExceededException", "MultipartException"},
    {"IllegalFormatException", "IllegalArgumentException"},
    {"IllegalFormatConversionException", "IllegalFormatException"},
    {"MissingFormatArgumentException", "IllegalFormatException"},
    {"MissingFormatWidthException", "IllegalFormatException"},
    {"UnknownFormatConversionException", "IllegalFormatException"},
    {"DateTimeException", "RuntimeException"},
    {"DateTimeParseException", "DateTimeException"},
    {"UnsupportedTemporalTypeException", "DateTimeException"},
    {"BeansException", "RuntimeException"},
    {"BeanCreationException", "BeansException"},
    {"BeanCurrentlyInCreationException", "BeanCreationException"},
    {"UnsatisfiedDependencyException", "BeanCreationException"},
    {"NoSuchBeanDefinitionException", "BeansException"},
    {"NoUniqueBeanDefinitionException", "NoSuchBeanDefinitionException"},
    {"BeanNotOfRequiredTypeException", "BeansException"},
    {"DataAccessException", "RuntimeException"},
    {"DataIntegrityViolationException", "DataAccessException"},
    {"DataAccessResourceFailureException", "DataAccessException"},
    {"InvalidDataAccessApiUsageException", "DataAccessException"},
    {"InvalidDataAccessResourceUsageException", "DataAccessException"},
    {"IncorrectResultSizeDataAccessException", "DataAccessException"},
    {"EmptyResultDataAccessException", "IncorrectResultSizeDataAccessException"},
    {"CannotAcquireLockException", "DataAccessException"},
    {"ObjectOptimisticLockingFailureException", "DataAccessException"},
    {"JpaObjectRetrievalFailureException", "DataAccessException"},
    {"TransactionException", "RuntimeException"},
    {"UnexpectedRollbackException", "TransactionException"},
    {"PropertyReferenceException", "RuntimeException"},
    {"JwtException", "RuntimeException"},
    /* java.security's, which are checked in Java (keys.hpp) */
    {"GeneralSecurityException", "RuntimeException"},
    {"NoSuchAlgorithmException", "GeneralSecurityException"},
    {"InvalidAlgorithmParameterException", "GeneralSecurityException"},
    {"InvalidParameterException", "IllegalArgumentException"},
    {"InvalidKeySpecException", "GeneralSecurityException"},
    {"InvalidKeyException", "GeneralSecurityException"},
    {"SignatureException", "GeneralSecurityException"},
    {"DecapsulateException", "GeneralSecurityException"},
    {"JwtEncodingException", "JwtException"},
    {"BadJwtException", "JwtException"},
    {"JwtValidationException", "BadJwtException"},
    /* @Async, TaskScheduler and CompletableFuture (boot/tasks.hpp) */
    {"ExecutionException", "Exception"},
    {"CompletionException", "RuntimeException"},
    {"TaskRejectedException", "RuntimeException"},
    /* coil.web.RestClient (web/client.hpp) */
    {"RestClientException", "RuntimeException"},
    {"ResourceAccessException", "RestClientException"},
    /* a request that no handler can be called for (codegen.c: web_status) */
    {"ServletException", "Exception"},
    {"MissingServletRequestParameterException", "ServletException"},
    {"MissingServletRequestPartException", "ServletException"},
    {"MissingRequestHeaderException", "ServletException"},
    {"HttpRequestMethodNotSupportedException", "ServletException"},
    {"NoHandlerFoundException", "ServletException"},
    {"NoResourceFoundException", "ServletException"},
    {"HttpMessageNotReadableException", "RuntimeException"},
    {"MethodArgumentTypeMismatchException", "IllegalArgumentException"},
    {"ValidationException", "RuntimeException"},
    {"WebServerException", "RuntimeException"},
    {"PortInUseException", "WebServerException"},
    /* coil.security (runtime/include/coil/security/web.hpp: detail::parent_of) */
    {"AuthenticationException", "RuntimeException"},
    {"BadCredentialsException", "AuthenticationException"},
    {"UsernameNotFoundException", "AuthenticationException"},
    {"InsufficientAuthenticationException", "AuthenticationException"},
    {"AuthenticationCredentialsNotFoundException", "AuthenticationException"},
    {"AuthenticationServiceException", "AuthenticationException"},
    {"InternalAuthenticationServiceException", "AuthenticationServiceException"},
    {"ProviderNotFoundException", "AuthenticationException"},
    {"AccountStatusException", "AuthenticationException"},
    {"DisabledException", "AccountStatusException"},
    {"LockedException", "AccountStatusException"},
    {"AccountExpiredException", "AccountStatusException"},
    {"CredentialsExpiredException", "AccountStatusException"},
    {"OAuth2AuthenticationException", "AuthenticationException"},
    {"InvalidBearerTokenException", "OAuth2AuthenticationException"},
    {"AccessDeniedException", "RuntimeException"},
    {"AuthorizationDeniedException", "AccessDeniedException"},
    {"CsrfException", "AccessDeniedException"},
    {"InvalidCsrfTokenException", "CsrfException"},
    {"MissingCsrfTokenException", "CsrfException"},
};

/* Exception classes with more to them. The runtime lends the errors it found
 * to pending() while it creates the object (runtime: validation.hpp). */
static const char others[] =
    "public class MethodArgumentNotValidException extends Exception {\n"
    "    private BindingResult bindingResult = BindingResult.pending();\n"
    "    public MethodArgumentNotValidException(String message) { super(message); }\n"
    "    public BindingResult getBindingResult() { return bindingResult; }\n"
    "    public Int getErrorCount() { return bindingResult.getErrorCount(); }\n"
    "    public List<FieldError> getAllErrors() { return bindingResult.getAllErrors(); }\n"
    "    public List<FieldError> getFieldErrors() { return bindingResult.getFieldErrors(); }\n"
    "    public FieldError getFieldError() { return bindingResult.getFieldError(); }\n"
    "}\n"
    "public class HandlerMethodValidationException extends RuntimeException {\n"
    "    private BindingResult errors = BindingResult.pending();\n"
    "    public HandlerMethodValidationException(String message) { super(message); }\n"
    "    public List<FieldError> getAllErrors() { return errors.getAllErrors(); }\n"
    "}\n"
    "public class ConstraintViolationException extends ValidationException {\n"
    "    private Set<ConstraintViolation> violations = ConstraintViolation.pending();\n"
    "    public ConstraintViolationException(String message) { super(message); }\n"
    "    public Set<ConstraintViolation> getConstraintViolations() { return violations; }\n"
    "}\n"
    /* The answer is the one that the client lends, as above. */
    "public class RestClientResponseException extends RestClientException {\n"
    "    private ResponseEntity<String> response = ResponseEntity.pending();\n"
    "    public RestClientResponseException(String message) { super(message); }\n"
    "    public Int getStatusCode() { return response.getStatusCode(); }\n"
    "    public String getResponseBodyAsString() {\n"
    "        String body = response.getBody();\n"
    "        return body == null ? \"\" : body;\n"
    "    }\n"
    "    public Map<String, String> getResponseHeaders() { return response.getHeaders(); }\n"
    "}\n"
    "public class HttpStatusCodeException extends RestClientResponseException {\n"
    "    public HttpStatusCodeException(String message) { super(message); }\n"
    "}\n"
    "public class HttpClientErrorException extends HttpStatusCodeException {\n"
    "    public HttpClientErrorException(String message) { super(message); }\n"
    "}\n"
    "public class HttpServerErrorException extends HttpStatusCodeException {\n"
    "    public HttpServerErrorException(String message) { super(message); }\n"
    "}\n"
    "public class ResponseStatusException extends RuntimeException {\n"
    "    private Int status;\n"
    "    private String reason;\n"
    "    public ResponseStatusException(Int status) { this(status, null, null); }\n"
    "    public ResponseStatusException(Int status, String reason) { this(status, reason, null); }\n"
    "    public ResponseStatusException(Int status, String reason, Throwable cause) {\n"
    "        super(null, cause);\n"
    "        this.status = status;\n"
    "        this.reason = reason;\n"
    "    }\n"
    "    public Int getStatusCode() { return status; }\n"
    "    public String getReason() { return reason; }\n"
    "    public String getMessage() { return reason == null ? \"\" + status : status + \" \\\"\" + reason + \"\\\"\"; }\n"
    "}\n";

const CompilationUnit *prelude_unit(Arena *arena, Diag *diag) {
    StrBuf b = {0};
    sb_append(&b, throwable);
    for (size_t i = 0; i < sizeof classes / sizeof classes[0]; i++) {
        const char *n = classes[i][0];
        sb_printf(&b,
                  "public class %s extends %s {\n"
                  "    public %s() {}\n"
                  "    public %s(String message) { super(message); }\n"
                  "    public %s(String message, Throwable cause) { super(message, cause); }\n"
                  "    public %s(Throwable cause) { super(cause); }\n"
                  "}\n",
                  n, classes[i][1], n, n, n, n);
    }
    sb_append(&b, others);
    SourceFile *src = arena_alloc(arena, sizeof *src);
    source_from_text(src, arena, "<coil.lang>", b.data, b.len);
    sb_free(&b);
    TokenList tokens = {0};
    CompilationUnit *unit = NULL;
    /* It is ours: a failure here is a bug in this file. */
    if (!lex_source(src, diag, &tokens) || !parse_unit(src, &tokens, arena, diag, &unit)) abort();
    vec_free(&tokens);
    return unit;
}
