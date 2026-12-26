module z;

import coil.Getter;
import coil.Setter;
import coil.data.Entity;
import coil.data.GeneratedValue;
import coil.data.Id;
import coil.data.ManyToOne;

@Entity
@Getter @Setter
public class Line {
    @Id @GeneratedValue
    private Int id;
    private String text;
    @ManyToOne
    private Receipt receipt;

    public Line() {}
    public Line(String text) { this.text = text; }
}
