module z;

import coil.Getter;
import coil.Setter;
import coil.data.Entity;

@Entity
@Getter @Setter
public class Dog extends Animal {
    private Int age;
    private Boolean trained;

    public Dog() {}
    public Dog(String name, Int age) {
        setName(name);
        this.age = age;
    }
    @Override
    public String sound() { return "woof"; }
}
