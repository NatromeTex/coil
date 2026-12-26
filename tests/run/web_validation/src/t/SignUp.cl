module t;

import coil.Getter;
import coil.Setter;
import coil.util.Date;
import coil.util.List;
import coil.util.Map;
import coil.validation.AssertTrue;
import coil.validation.DecimalMin;
import coil.validation.Digits;
import coil.validation.Email;
import coil.validation.Max;
import coil.validation.Min;
import coil.validation.NotEmpty;
import coil.validation.Past;
import coil.validation.Pattern;
import coil.validation.Positive;
import coil.validation.Valid;

@Getter
@Setter
public class SignUp extends Person {
    private static final Int ADULT = 18;

    @Email
    private String email;
    @Min(ADULT) @Max(150)
    private Int age;
    @DecimalMin(value = "0.5", inclusive = false)
    @Digits(integer = 3, fraction = 2)
    private Double price;
    @Positive
    private Int amount;
    @Past
    private Date birthday;
    @Pattern(regexp = "^(?=.*[A-Z])(?=.*\\d).{8,}$", message = "needs 8 characters, a capital and a digit")
    private String password;
    private String repeated;
    @Valid
    private Address address;
    @Valid @NotEmpty
    private List<Address> others = List.of(new Address("Main", "12345"));
    @Valid
    private Map<String, Address> named;

    @AssertTrue(message = "passwords must be the same")
    public Boolean isPasswordRepeated() {
        return password == null || password.equals(repeated);
    }
}
