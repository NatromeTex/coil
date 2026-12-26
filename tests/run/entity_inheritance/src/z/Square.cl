module z;

import coil.Getter;
import coil.Setter;
import coil.data.Entity;
import coil.util.DateTime;

@Entity
@Getter @Setter
public class Square extends Shape {
    private Double side;
    private DateTime cut;

    @Override
    public Double area() { return side * side; }
}
