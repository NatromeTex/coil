module c;

import coil.Getter;
import coil.Setter;
import coil.data.AttributeOverride;
import coil.data.AttributeOverrides;
import coil.data.Column;
import coil.data.Embedded;
import coil.data.Entity;
import coil.data.JdbcTypeCode;
import coil.data.SqlTypes;
import coil.util.List;
import coil.util.Map;

@Entity
@Getter @Setter
public class Shop extends Base {
    private String name;
    @Embedded
    private Address address;
    @Embedded
    @AttributeOverrides({
        @AttributeOverride(name = "city", column = @Column(name = "billing_city", length = 80)),
        @AttributeOverride(name = "street", column = @Column(name = "billing_street")),
        @AttributeOverride(name = "at.lat", column = @Column(name = "billing_lat"))
    })
    @AttributeOverride(name = "at.lon", column = @Column(name = "billing_lon"))
    private Address billing;
    @JdbcTypeCode(SqlTypes.JSON)
    private List<String> tags;
    @JdbcTypeCode(SqlTypes.JSON)
    private Map<String, Int> stock;
    @JdbcTypeCode(SqlTypes.JSON) @Column(name = "more")
    private Extra extra;

    public Shop() {}
    public Shop(String name) { this.name = name; }
}
