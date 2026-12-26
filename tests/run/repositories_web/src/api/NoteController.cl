module api;

import coil.boot.Autowired;
import coil.data.Page;
import coil.data.Direction;
import coil.data.PageRequest;
import coil.data.Pageable;
import coil.data.PageableDefault;
import coil.data.Sort;
import coil.data.Transactional;
import coil.http.HttpStatus;
import coil.http.ResponseEntity;
import coil.util.List;
import coil.util.Optional;
import coil.web.PathVariable;
import coil.web.RequestBody;
import coil.web.RequestParam;
import coil.web.RestController;
import coil.web.RouteMapping;
import coil.web.httpMethod.Delete;
import coil.web.httpMethod.Get;
import coil.web.httpMethod.Post;

@RestController
@RouteMapping("/notes")
public class NoteController {
    @Autowired
    private NoteRepository notes;

    @Post
    public ResponseEntity<Note> add(@RequestBody Note note) {
        return new ResponseEntity<>(notes.save(note), HttpStatus.CREATED);
    }

    @Get
    public Page<Note> list(@RequestParam(defaultValue = "0") Int page, @RequestParam(defaultValue = "2") Int size) {
        return notes.findByDone(false, PageRequest.of(page, size, Sort.by("text")));
    }

    @Get("/pages")
    public Page<Note> pages(Pageable page) {
        return notes.findAll(page);
    }

    @Get("/described")
    public String described(@PageableDefault(size = 5, sort = {"done", "text"}, direction = Direction.DESC) Pageable page,
                            Sort sort) {
        return page + " / " + sort;
    }

    @Get("/{id}")
    public ResponseEntity<Note> get(@PathVariable Int id) {
        return notes.findById(id).map(n -> ResponseEntity.ok(n)).orElse(ResponseEntity.notFound());
    }

    @Get("/search")
    public Optional<Note> search(@RequestParam String text) {
        return notes.findFirstByTextContainingIgnoreCaseOrderById(text);
    }

    @Post("/all")
    @Transactional
    public Int addAll(@RequestBody List<Note> all) {
        for (Note n : all) {
            if (n.getText() == null) throw new IllegalArgumentException("a note needs a text");
            notes.save(n);
        }
        return notes.count();
    }

    @Delete("/{id}")
    public void delete(@PathVariable Int id) {
        notes.deleteById(id);
    }
}
