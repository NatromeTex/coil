module shop;

import coil.Getter;
import coil.Setter;
import coil.data.Entity;
import coil.data.GeneratedValue;
import coil.data.Id;
import coil.data.Index;
import coil.data.Table;

// In a single table, the root can name the columns of its subclasses.
@Entity
@Table(name = "shape", indexes = @Index(columnList = "dtype, radius", unique = true))
@Getter
@Setter
public class Shape {
    @Id
    @GeneratedValue
    private Int id;
}
