module shop;

import coil.Getter;
import coil.Setter;
import coil.data.Entity;
import coil.data.GeneratedValue;
import coil.data.Id;
import coil.data.Inheritance;
import coil.data.InheritanceType;
import coil.data.Table;

@Entity
@Inheritance(strategy = InheritanceType.JOINED)
@Getter
@Setter
public class Note {
    @Id
    @GeneratedValue
    private Int id;
    private Int room;
    private Int number;
}
