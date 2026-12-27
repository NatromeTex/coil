module shop;

import coil.Getter;
import coil.Setter;
import coil.data.Entity;

@Entity
@Getter
@Setter
public class Circle extends Shape {
    private Int radius;
}
