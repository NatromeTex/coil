module shop;

import coil.Getter;
import coil.Setter;
import coil.data.Entity;
import coil.data.Table;
import coil.data.UniqueConstraint;

// With JOINED, the first goes on note, which has the columns.
@Entity
@Table(name = "photo", uniqueConstraints = {@UniqueConstraint(columnNames = {"room", "number"}),
                                            @UniqueConstraint(columnNames = {"id", "url"})})
@Getter
@Setter
public class Photo extends Note {
    private String url;
}
