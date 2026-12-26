module t;

import coil.Getter;
import coil.Setter;
import coil.validation.NotNull;
import coil.validation.Size;

@Getter
@Setter
public class Person {
    @NotNull
    @Size(min = 2, max = 10)
    private String name;
}
