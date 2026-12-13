module a;

import coil.data.Entity;
import coil.data.Id;
import coil.data.Transient;
import coil.util.Date;

@Entity
public class Person {
    @Id
    public Int id;
    public String name;
    public Int age;
    public Boolean active;
    public Date birthday;
    @Transient
    public String note;
}
