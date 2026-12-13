module api;

import coil.Getter;
import coil.Setter;
import coil.data.Entity;
import coil.data.GeneratedValue;
import coil.data.Id;
import coil.data.ManyToOne;

@Entity
@Getter
@Setter
public class Book {
    @Id
    @GeneratedValue
    private Int id;
    private String title;
    @ManyToOne
    private Author author;
}
