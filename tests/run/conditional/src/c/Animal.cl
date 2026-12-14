module c;

public abstract class Animal {
    public String name = "?";

    public abstract String sound();

    public void rename(String to) { name = to; }
}
