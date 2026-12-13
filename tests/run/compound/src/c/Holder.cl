module c;

import coil.util.List;

public class Holder {
    public Counter next = new Counter();
    public List<Counter> all = List.of(new Counter(), new Counter());
}
