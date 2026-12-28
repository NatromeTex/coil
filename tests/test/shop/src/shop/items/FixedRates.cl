module shop.items;

import coil.boot.Component;

@Component
public class FixedRates implements Rates {
    public Double rate(String currency) {
        if (currency.equals("EUR")) return 0.5;
        throw new NoSuchCurrency("no rate for " + currency);
    }

    public void refresh() {}
}
