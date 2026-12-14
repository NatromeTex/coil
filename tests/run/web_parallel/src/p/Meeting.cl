module p;

import coil.boot.Component;
import coil.util.List;

// Requests change its fields at the same time: its methods wait for each other.
@Component
public class Meeting {
    private Int arrived = 0;
    private List<Int> seen = new List<>();

    public void arrive() {
        arrived++;
        seen.add(arrived);
    }

    public Int count() {
        return arrived;
    }

    public Int recorded() {
        return seen.size();
    }
}
