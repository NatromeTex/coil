// The server of tests/net/websocket.py.
entry t.App;

import coil.boot.Application;
import coil.boot.CoilApplication;

@Application
public class App {
    public static void main() {
        CoilApplication.run(App.class);
    }
}
