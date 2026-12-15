module t;

public enum Color {
    RED(255, 0, 0),
    GREEN(0, 255, 0),
    BLUE(0, 0, 255);

    private final Int r;
    private final Int g;
    private final Int b;

    Color(Int r, Int g, Int b) {
        this.r = r;
        this.g = g;
        this.b = b;
    }

    public String hex() { return String.format("#%02x%02x%02x", r, g, b); }

    public Color next() { return values()[(ordinal() + 1) % values().length]; }
}
