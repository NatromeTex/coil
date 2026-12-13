module t;

import coil.Getter;
import coil.Setter;

@Getter
@Setter
public class Dog extends Animal {
    private Boolean good = true;
    private Animal friend;

    public String getKind() { return "dog"; }
}
