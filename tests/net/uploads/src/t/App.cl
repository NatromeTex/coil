// The server of tests/net/uploads.py, which runs it in a directory with
// empty tmp/ (the upload location) and saved/ directories.
entry t.App;

import coil.boot.Application;
import coil.boot.CoilApplication;

@Application
public class App {
    public static void main() {
        CoilApplication.run(App.class);
    }
}
