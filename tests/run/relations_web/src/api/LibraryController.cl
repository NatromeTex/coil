module api;

import coil.boot.Autowired;
import coil.http.ResponseEntity;
import coil.util.List;
import coil.web.PathVariable;
import coil.web.RequestBody;
import coil.web.RestController;
import coil.web.httpMethod.Delete;
import coil.web.httpMethod.Get;
import coil.web.httpMethod.Post;

@RestController
public class LibraryController {
    @Autowired
    private AuthorRepository authors;
    @Autowired
    private BookRepository books;

    @Post("/authors")
    public Author add(@RequestBody Author author) { return authors.save(author); }

    @Get("/authors/{id}")
    public ResponseEntity<Author> get(@PathVariable Int id) {
        return authors.findById(id).map(a -> ResponseEntity.ok(a)).orElse(ResponseEntity.notFound());
    }

    @Post("/books")
    public Book add(@RequestBody Book book) { return books.save(book); }

    @Get("/books/by/{name}")
    public List<Book> by(@PathVariable String name) { return books.findByAuthorNameOrderByTitle(name); }

    @Delete("/authors/{id}")
    public void delete(@PathVariable Int id) { authors.deleteById(id); }
}
