module t;

public record Item(String name, Size size, Int[] scores) {
    public Item {
        if (name == null) throw new IllegalArgumentException("an item needs a name");
    }

    public Int total() {
        Int sum = 0;
        for (Int s : scores) sum += s;
        return sum;
    }
}
