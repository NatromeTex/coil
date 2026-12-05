module sem.util;

public class MathUtil {
    public static final Double PI = 3.14159;

    public static Int gcd(Int a, Int b) {
        while (b != 0) {
            Int t = a % b;
            a = b;
            b = t;
        }
        return a;
    }

    public static Int clamp(Int v, Int lo, Int hi) {
        if (v < lo) return lo;
        if (v > hi) return hi;
        return v;
    }
}
