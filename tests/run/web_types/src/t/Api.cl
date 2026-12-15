module t;

import coil.util.List;
import coil.web.PathVariable;
import coil.web.RequestBody;
import coil.web.RequestParam;
import coil.web.RestController;
import coil.web.httpMethod.Get;
import coil.web.httpMethod.Post;

@RestController
public class Api {
    @Get("/item")
    public Item item() { return new Item("box", Size.LARGE, new Int[] {1, 2, 3}); }

    @Post("/item")
    public String read(@RequestBody Item item) {
        return item.name() + " " + item.size() + " " + item.total() + " " + item.equals(new Item("box", Size.SMALL, item.scores()));
    }

    @Get("/sizes")
    public Size[] sizes() { return Size.values(); }

    @Get("/size/{s}")
    public Size size(@PathVariable Size s) { return s; }

    @Get("/pick")
    public String pick(@RequestParam List<Size> sizes) { return sizes + " " + sizes.get(0).ordinal(); }

    @Post("/sizes")
    public Int count(@RequestBody List<Size> sizes) { return sizes.size(); }
}
