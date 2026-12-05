entry sem.Main;

import coil.Logger;

import sem.util.MathUtil;

// Exercises Phase 2 semantics end to end; output is compared to main.out.
@Logger
public class Main {

    // Static init order follows dependencies, not declaration order.
    static final Int DOUBLED = BASE * 2;
    static final Int BASE = 21;
    static Int calls = 0;

    Int counter = 10;
    Int next = counter + 1;
    final String label = "main";

    static Boolean touch(Boolean result) {
        calls = calls + 1;
        return result;
    }

    Int bump(Int by) {
        counter = counter + by;
        return counter;
    }

    static String describe(Int n) {
        if (n < 0) {
            return "negative";
        } else if (n == 0) {
            return "zero";
        } else {
            return "positive";
        }
    }

    static Int fib(Int n) {
        if (n < 2) return n;
        return fib(n - 1) + fib(n - 2);
    }

    static Int loopForever() {
        while (true) {
            return 7;
        }
    }

    void main() {
        log.info("statics: " + DOUBLED + " " + BASE);
        log.info("fields: " + counter + " " + next + " " + label);
        log.info("bump: " + bump(5) + " -> " + counter);

        // Arithmetic and precedence
        log.info("prec: " + (1 + 2 * 3 - 4 / 2 % 3));
        log.info("neg div: " + (-7 / 2) + " rem: " + (-7 % 2));
        Int big = 9223372036854775807;
        log.info("wrap: " + (big + 1));
        log.info("hex: " + 0xFF);

        // Floating point
        Double d = 2.5;
        Float f = 1.5;
        Double mixed = d * 2 + f;
        log.info("double: " + d + " float: " + f + " mixed: " + mixed);
        log.info("whole: " + (d * 2) + " tiny: " + 1e-7 + " big: " + 1e21);
        log.info("int to double: " + (7 / 2.0));

        // Strings, chars, bools
        log.info("char: " + 'x' + " unicode: " + 'é' + " escapes: [\t] \"q\" \\ '");
        log.info("bool: " + (1 < 2) + " " + !(1 < 2) + " " + ("a" == "a") + " " + ("a" != "b"));
        log.info("concat order: " + 1 + 2 + " vs " + (1 + 2));
        String s = "a";
        s = s + 'b' + 3 + true;
        log.info("built: " + s);

        // Short-circuit evaluation
        Boolean r = touch(false) && touch(true);
        Boolean r2 = touch(true) || touch(false);
        log.info("short circuit: " + r + " " + r2 + " calls=" + calls);

        // Control flow
        Int sum = 0;
        for (Int i = 1; i <= 10; i = i + 1) {
            if (i % 2 == 0) sum = sum + i;
        }
        log.info("even sum: " + sum);
        Int n = 3;
        while (n > 0) {
            log.info("countdown " + n);
            n = n - 1;
        }
        log.info(describe(-5) + " " + describe(0) + " " + describe(5));
        log.info("fib(20) = " + fib(20));
        log.info("loop: " + loopForever());

        // Other classes
        log.info("gcd: " + MathUtil.gcd(84, 36) + " pi: " + MathUtil.PI);
        log.info("clamp: " + MathUtil.clamp(15, 0, 10) + " " + MathUtil.clamp(-3, 0, 10));

        // Locals start as null; assignment is an expression
        Int z;
        String empty;
        Int a;
        Int b;
        a = b = 4;
        log.warn("defaults: " + z + " [" + empty + "] chained: " + a + b);
        log.error("done");
    }
}
