module z;

import coil.Getter;
import coil.Setter;
import coil.data.CascadeType;
import coil.data.Entity;
import coil.data.GeneratedValue;
import coil.data.Id;
import coil.data.ManyToOne;
import coil.data.OneToMany;
import coil.util.List;

@Entity
@Getter @Setter
public class Receipt {
    @Id @GeneratedValue
    private Int id;
    @ManyToOne(cascade = CascadeType.ALL)
    private Payment payment;
    @OneToMany(mappedBy = "receipt", cascade = CascadeType.ALL, orphanRemoval = true)
    private List<Line> lines;

    public Receipt() {}
    public Receipt(Payment payment) { this.payment = payment; }
}
