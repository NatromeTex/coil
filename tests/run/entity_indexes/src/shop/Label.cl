module shop;

import coil.Getter;
import coil.Setter;
import coil.data.Entity;
import coil.data.GeneratedValue;
import coil.data.Id;

@Entity
@Getter
@Setter
public class Label {
    @Id
    @GeneratedValue
    private Int id;
    private String text;
}
