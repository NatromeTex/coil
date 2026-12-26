module v;

import coil.Getter;
import coil.Setter;
import coil.data.Entity;
import coil.data.GeneratedValue;
import coil.data.GenerationType;
import coil.data.Id;
import coil.validation.Email;
import coil.validation.NotBlank;

@Entity
@Getter
@Setter
public class Customer {
    @Id
    @GeneratedValue(strategy = GenerationType.IDENTITY)
    private Int id;
    @NotBlank
    private String name;
    @Email
    private String email;
}
