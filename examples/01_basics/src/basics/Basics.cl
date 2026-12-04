entry basics.Basics;

import coil.Logger;

@Logger
public class Basics {

    static Int add(Int a, Int b) {
        return a + b;
    }

    static Int factorial(Int n) {
        Int result = 1;
        while (n > 1) {
            result = result * n;
            n = n - 1;
        }
        return result;
    }

    void main() {
        Int sum = add(2, 3);
        String greeting = "sum is ";

        if (sum == 5) {
            log.info(greeting + sum);
        } else {
            log.info("unexpected sum");
        }

        log.info("5! = " + factorial(5));
    }
}
