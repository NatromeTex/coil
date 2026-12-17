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
    {"FileNotFoundException", "IOException"},
    {"InterruptedException", "Exception"},
    {"TimeoutException", "Exception"},
    {"SQLException", "Exception"},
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
    {"StringIndexOutOfBoundsException", "IndexOutOfBoundsException"},
    {"ArrayIndexOutOfBoundsException", "IndexOutOfBoundsException"},
    {"NegativeArraySizeException", "RuntimeException"},
    {"MatchException", "RuntimeException"},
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
    {"CannotAcquireLockException", "DataAccessException"},
    {"ObjectOptimisticLockingFailureException", "DataAccessException"},
    {"JpaObjectRetrievalFailureException", "DataAccessException"},
    {"TransactionException", "RuntimeException"},
    {"UnexpectedRollbackException", "TransactionException"},
    {"PropertyReferenceException", "RuntimeException"},
    {"JwtException", "RuntimeException"},
    {"JwtEncodingException", "JwtException"},
    {"BadJwtException", "JwtException"},
    {"JwtValidationException", "BadJwtException"},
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
