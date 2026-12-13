module library;

import coil.Getter;
import coil.Setter;
import coil.json.JsonAlias;
import coil.json.JsonIgnore;
import coil.json.JsonProperty;

public abstract class Base {
    @JsonProperty("_id")
    private Int id = 1;
    @JsonIgnore
    public String hidden = "h";

    public Int size() { return 3; }

    @JsonIgnore
    public Int getCost() { return 10; }

    @JsonProperty("shout")
    public String getName() { return "base"; }
}
