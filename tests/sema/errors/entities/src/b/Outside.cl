module b;

import coil.data.Entity;
import coil.data.GeneratedValue;
import coil.data.GenerationType;
import coil.data.Id;

@Entity
public class Outside {
    @Id
    @GeneratedValue(strategy = GenerationType.SEQUENCE)
    Int id;
}
