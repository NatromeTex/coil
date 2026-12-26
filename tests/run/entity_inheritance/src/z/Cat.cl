module z;

import coil.Getter;
import coil.Setter;
import coil.data.Entity;

@Entity
@Getter @Setter
public class Cat extends Animal {
    private Int age;

    public Cat() {}
    public Cat(String name, Int age) {
        setName(name);
        this.age = age;
    }
    @Override
    public String sound() { return "meow"; }
}
