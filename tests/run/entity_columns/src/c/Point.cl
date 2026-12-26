module c;

import coil.Getter;
import coil.Setter;
import coil.data.Embeddable;

@Embeddable
@Getter @Setter
public class Point {
    private Double lat;
    private Double lon;

    public Point() {}
    public Point(Double lat, Double lon) {
        this.lat = lat;
        this.lon = lon;
    }
    public String toString() { return lat + "/" + lon; }
}
