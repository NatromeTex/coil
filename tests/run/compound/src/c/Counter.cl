module c;

public class Counter {
    public static Int total = 0;
    public Int n = 0;
    public String text = "";

    public Counter add(Int by) {
        n += by;
        this.text += by + ";";
        return this;
    }
}
