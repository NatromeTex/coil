module shop.items;

public abstract class Rounding {
    protected Int digits = 2;

    public abstract Double round(Double amount);

    public String describe() { return "to " + digits; }
}
