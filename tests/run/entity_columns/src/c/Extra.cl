module c;

import coil.Getter;
import coil.Setter;
import coil.util.List;

@Getter @Setter
public class Extra {
    private String note;
    private List<Int> sizes;
    private Point at;

    public Extra() {}
    public Extra(String note, List<Int> sizes) {
        this.note = note;
        this.sizes = sizes;
    }
}
