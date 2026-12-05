module lib;

public class Api {
    private static Int secret = 1;
    static Int internal = 2;
    public static Int open = 3;

    private static void privateHelper() {}
    static void packageHelper() {}
}

class Hidden {}
