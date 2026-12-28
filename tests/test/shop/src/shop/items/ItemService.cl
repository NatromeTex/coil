module shop.items;

import coil.boot.Service;
import coil.boot.Value;
import coil.util.List;

@Service
public class ItemService {
    private final ItemRepository items;
    private final Mailer mailer;
    private final Rates rates;
    @Value("${shop.greeting}")
    private String greeting;

    public ItemService(ItemRepository items, Mailer mailer, Rates rates) {
        this.items = items;
        this.mailer = mailer;
        this.rates = rates;
    }

    public Item add(String name, Double price) {
        if (price < 0.0) throw new IllegalArgumentException("price must not be negative");
        Item saved = items.save(new Item(name, price));
        mailer.send("shop@x.org", greeting + ": " + name);
        return saved;
    }

    public Item find(Int id) { return items.findById(id).orElse(null); }

    public List<Item> all() { return items.findAll(); }

    public Double priceIn(Int id, String currency) { return rates.convert(find(id).getPrice(), currency); }
}
