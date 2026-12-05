entry app.App;

import lib.Hidden;
import lib.Api;
import lib.Nothing;
import lib;

public class App {
    void main() {
        Int a = Api.secret;
        Int b = Api.internal;
        Int c = Api.open;
        Api.privateHelper();
        Api.packageHelper();
    }
}
