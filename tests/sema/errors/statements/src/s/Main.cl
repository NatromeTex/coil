entry s.Main;

import coil.util.List;

public class Main {
    static class NotCloseable {
        void close() {}
    }

    static void main() {
        // var
        var a;
        var b = null;
        var c = {1, 2};
        var d = x -> x;
        // switch
        Int i = 2;
        Double dd = 1.5;
        switch (dd) {
            case 1 -> i = 1;
        }
        switch (i) {
            case 1 -> i = 1;
            case 1 -> i = 2;
        }
        switch (i) {
            case i -> i = 1;
        }
        Int r = switch (i) {
            case 1 -> 10;
        };
        Int y = switch (i) {
            case 1:
                i = 3;
            default:
                yield 4;
        };
        Int z = switch (i) {
            case 1 -> {
                return;
            }
            default -> 0;
        };
        yield 5;
        // labels
        outer:
        for (Int k = 0; k < 3; k++) {
            outer:
            while (true) break outer;
        }
        break nowhere;
        lbl:
        {
            continue lbl;
        }
        // bitwise
        Double bd = 1.5 & 2;
        Boolean bb = ~true;
        Int sh = 1 << 2.0;
        // try-with-resources
        try (NotCloseable n = new NotCloseable()) {
        }
        try (String t = "x") {
        }
        // arrays
        Int[] arr = new Int[3];
        String s = arr[0];
        arr.length = 4;
        List<Int> list = List.of(1);
        Int first = list[0];
        Int[] bad = {"a"};
        Int[] neg = new Int[2.5];
    }
}
