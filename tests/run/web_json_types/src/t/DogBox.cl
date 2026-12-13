module t;

import coil.Getter;
import coil.Setter;

@Getter
@Setter
public class DogBox extends Box<Dog> {
    private String colour;
}
