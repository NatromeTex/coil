entry j.Main;

import coil.Getter;
import coil.Setter;
import coil.json.JsonAlias;
import coil.json.JsonIgnore;
import coil.json.JsonProperty;

@JsonIgnore
public class Main {
    static void main() {}

    @JsonProperty("same")
    public Int a;
    @JsonProperty("same")
    public Int b;
    @JsonProperty(1)
    public Int number;
    @JsonProperty(name = "x")
    public Int wrongArgument;
    @JsonProperty(access = JsonProperty.Access.SECRET)
    public Int access;
    @JsonProperty({"a", "b"})
    public Int list;
    @JsonAlias
    public Int noAlias;
    @JsonAlias({"a", 2})
    public Int badAlias;
    @JsonAlias({@JsonIgnore})
    public Int nested;
    @JsonIgnore
    @JsonIgnore
    public Int twice;
    @JsonIgnore("yes")
    public Int text;
    @JsonIgnore
    public static Int fixed;
    @JsonProperty("m")
    public void nothing() {}
    @JsonAlias("m")
    public Int two(Int a, Int b) { return a; }
    @JsonIgnore
    public Main() {}
}
