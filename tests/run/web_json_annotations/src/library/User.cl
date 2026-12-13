module library;

import coil.Getter;
import coil.Setter;
import coil.json.JsonAlias;
import coil.json.JsonIgnore;
import coil.json.JsonProperty;

@Getter
@Setter
public class User {
    @JsonProperty("user_name")
    private String name;

    @JsonAlias({"mail", "e-mail"})
    private String email;

    @JsonProperty(access = JsonProperty.Access.WRITE_ONLY)
    private String password;

    @JsonIgnore
    private Int failedLogins;
}
