module t;

import coil.Getter;
import coil.Setter;
import coil.util.Date;
import coil.util.List;

@Getter
@Setter
public class Movie {
    private String title;
    private Int year;
    private List<String> tags;
    public Date released;
    public Genre genre;
}
