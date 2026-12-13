module api;

import coil.Getter;
import coil.Setter;
import coil.data.Entity;
import coil.data.GeneratedValue;
import coil.data.Id;

@Entity
@Getter
@Setter
public class Note {
    @Id
    @GeneratedValue
    private Int id;
    private String text;
    private Boolean done = false;
}
