module a;

import b.Far;
import coil.data.CascadeType;
import coil.data.Column;
import coil.data.Entity;
import coil.data.Id;
import coil.data.JoinColumn;
import coil.data.JoinTable;
import coil.data.ManyToMany;
import coil.data.ManyToOne;
import coil.data.OneToMany;
import coil.data.OneToOne;
import coil.util.List;

@Entity
public class Wrong {
    @Id
    public Int id;
    public Third bare;
    public List<Other> bareList;
    @ManyToOne
    public Plain plain;
    @OneToMany(mappedBy = "wrong")
    public Other notList;
    @ManyToOne
    public List<Third> notOne;
    @OneToMany
    public List<Other> noMappedBy;
    @OneToMany(mappedBy = "nope")
    public List<Other> nope;
    @OneToMany(mappedBy = "wrongs")
    public List<Other> otherKind;
    @ManyToMany(mappedBy = "wrongs")
    public List<Other> bothMapped;
    @OneToOne(mappedBy = "wrong")
    public Third inverse;
    @ManyToOne(cascade = CascadeType.SOME)
    public Third cascade;
    @ManyToOne(cascade = {CascadeType.ALL, 1})
    public Third cascadeList;
    @ManyToOne(fetch = CascadeType.ALL)
    public Third fetch;
    @ManyToOne(optional = {true})
    public Third optional;
    @ManyToOne(orphanRemoval = true)
    public Third orphan;
    @ManyToOne
    @Column(name = "x")
    public Third column;
    @ManyToOne
    @JoinColumn(name = "bare_id")
    public Third first;
    @ManyToOne
    @JoinColumn(name = "bare_id")
    public Third second;
    @JoinColumn(name = "y")
    public Int join;
    @OneToMany(mappedBy = "wrong")
    @JoinColumn(name = "y")
    public List<Other> joinMany;
    @ManyToOne
    @JoinTable(name = "y")
    public Third joinTable;
    @ManyToMany
    @JoinTable(name = "third")
    public List<Third> tableTaken;
    @ManyToMany
    @JoinTable(joinColumns = "x")
    public List<Third> joinString;
    @ManyToMany
    @JoinTable(joinColumns = @JoinColumn(name = "a"), inverseJoinColumns = @JoinColumn(name = "a"))
    public List<Third> sameColumns;
    @ManyToMany
    @JoinTable(joinColumns = @Id)
    public List<Third> joinOther;
    @ManyToOne
    @OneToOne
    public Third two;
    @ManyToOne
    public static Third fixed;
    @ManyToOne
    public Far far;
    @ManyToMany
    public List<Other> good;
    @Column(name = @Id)
    public Int nested;
    @Column(name = {"a"})
    public Int listed;

    @ManyToOne
    void method() {}
}
