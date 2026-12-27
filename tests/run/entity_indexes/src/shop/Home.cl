module shop;

import coil.Getter;
import coil.Setter;
import coil.data.Embeddable;

@Embeddable
@Getter
@Setter
public class Home {
    private String city;
    private String street;
}
