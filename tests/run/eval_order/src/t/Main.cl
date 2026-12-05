entry t.Main;

import coil.Logger;
import coil.util.List;

// Java evaluates operands and arguments left to right.
@Logger
public class Main {
    static Int counter = 0;

    static Int next() {
        counter = counter + 1;
        return counter;
    }

    static String pair(Int a, Int b) {
        return a + "," + b;
    }

    static void main() {
        log.info("args: {}", pair(next(), next()));
        log.info("operands: {} {}", next() - next(), "" + next() + next());
        log.info("log args: {} {} {}", next(), counter, next());
        Int x = 1;
        log.info("assignment in operand: {}", x + (x = 5));
        List<Int> xs = new List<>();
        log.info("list: {} {} {}", xs.add(next()), xs.add(next()), xs);
        log.info("varargs: {}", List.of(next(), next(), next()));
    }
}
