module t;

import coil.Getter;

// JSON: getters and public fields, in field order, then getter-only
// properties; `secret` has neither.
public class User {
    @Getter Int id;
    @Getter String name;
    @Getter Int age;
    @Getter Boolean active;
    public String role = "member";
    String secret = "hidden";

    public User(Int id, String name, Int age) {
        this.id = id;
        this.name = name;
        this.age = age;
        active = true;
    }

    public String getDisplay() {
        return name + " (" + age + ")";
    }
}
