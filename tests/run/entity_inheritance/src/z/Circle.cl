module z;

import coil.Getter;
import coil.Setter;
import coil.data.Entity;

@Entity
@Getter @Setter
public class Circle extends Shape {
    private Double radius;

    @Override
    public Double area() { return 3.0 * radius * radius; }
}
