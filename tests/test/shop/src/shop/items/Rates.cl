module shop.items;

public interface Rates {
    Double rate(String currency);

    default Double convert(Double amount, String currency) { return amount * rate(currency); }

    void refresh();
}
