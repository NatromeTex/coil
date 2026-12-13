module api;

import coil.Getter;
import coil.Setter;
import coil.data.CascadeType;
import coil.data.Entity;
import coil.data.GeneratedValue;
import coil.data.Id;
import coil.data.OneToMany;
import coil.util.List;

@Entity
@Getter
@Setter
public class Author {
    @Id
    @GeneratedValue
    private Int id;
    private String name;
    @OneToMany(mappedBy = "author", cascade = CascadeType.ALL, orphanRemoval = true)
    private List<Book> books = new List<>();
}
