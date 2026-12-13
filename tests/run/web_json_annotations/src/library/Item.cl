module library;

import coil.Getter;
import coil.Setter;
import coil.json.JsonAlias;
import coil.json.JsonIgnore;
import coil.json.JsonProperty;

public class Item extends Base {
    private static final String KEY = "a \"b\"";

    @JsonProperty(KEY)
    public Int quoted = 2;

    @JsonProperty("constant")
    private final Int fixed = 7;

    @JsonProperty(value = "stamp", access = JsonProperty.Access.READ_ONLY)
    public String created = "now";

    @Getter
    @JsonIgnore(false)
    private Int shown = 4;

    private String secret = "s";

    @JsonIgnore
    public String getSecret() { return secret; }

    @JsonProperty
    public void setSecret(String s) { secret = s; }

    @JsonProperty("total")
    Int sum() { return quoted + shown; }

    @JsonProperty("take")
    private void accept(Int n) { quoted = n; }

    public Int getCost() { return 20; }

    public String getName() { return "item"; }

    public String reveal() { return secret; }
}
