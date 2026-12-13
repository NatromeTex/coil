module t;

import coil.Getter;
import coil.Setter;

@Getter
@Setter
public abstract class Animal implements Named {
    private Int id;
    private String name;
    private String secret;
    public Int legs = 4;

    private String getSecret() { return secret; }

    public String getKind() { return "animal"; }
}
