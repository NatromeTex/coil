module shop.items;

import coil.http.HttpStatus;
import coil.http.ResponseEntity;
import coil.util.List;
import coil.web.PathVariable;
import coil.web.RequestBody;
import coil.web.RestController;
import coil.web.httpMethod.Get;
import coil.web.httpMethod.Post;

@RestController
public class ItemController {
    private final ItemService service;

    public ItemController(ItemService service) { this.service = service; }

    @Get("/items")
    public List<Item> all() { return service.all(); }

    @Get("/items/{id}")
    public ResponseEntity<Item> one(@PathVariable Int id) {
        Item item = service.find(id);
        if (item == null) return ResponseEntity.notFound();
        return ResponseEntity.ok(item);
    }

    @Post("/items")
    public ResponseEntity<Item> add(@RequestBody Item item) {
        return new ResponseEntity<>(service.add(item.getName(), item.getPrice()), HttpStatus.CREATED);
    }
}
