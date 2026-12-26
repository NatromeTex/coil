module t;

import coil.validation.NotBlank;
import coil.validation.Pattern;

/* The constraints of a record's components. */
public record Address(@NotBlank String street, @Pattern(regexp = "\\d{5}", message = "must be 5 digits, not match {regexp}") String zip) {}
