module shop.items;

public class NoSuchCurrency extends RuntimeException {
    public NoSuchCurrency(String message) { super(message); }
}
