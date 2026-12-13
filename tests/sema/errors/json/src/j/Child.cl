module j;

import coil.Getter;
import coil.Setter;
import coil.json.JsonAlias;
import coil.json.JsonIgnore;
import coil.json.JsonProperty;

public class Child extends Parent {
    @JsonProperty("id")
    private Int other;
}
