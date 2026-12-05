module app.web;

import coil.Logger;
import coil.web.RouteMapping;

@Logger
@RouteMapping(value = Routes.BASE, method = "GET")
public final class Controller {
    private static final Int LIMIT = 10;
    protected String name;
    Int counter = LIMIT * 2;

    @Get("/items")
    public static void list(@Path Int id, final String query) {
    }

    @Marker()
    List<String> names() {
        return new List<String>();
    }
}

class Second {
}

class Third {
    Int x;

    public Third(Int x) {
        this.x = x;
    }

    Third() {
        this(0);
    }

    Third self() {
        return this;
    }
}
