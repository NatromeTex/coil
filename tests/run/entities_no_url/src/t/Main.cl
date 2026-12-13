entry t.Main;

import coil.boot.Application;
import coil.boot.CoilApplication;
import coil.data.Entity;
import coil.data.Id;

@Application
public class Main {
    static void main() {
        CoilApplication.run(Main.class);
    }
}

@Entity
class Note {
    @Id Int id;
}
