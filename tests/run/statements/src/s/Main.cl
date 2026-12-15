entry s.Main;

import coil.util.Arrays;
import coil.util.List;

import coil.Logger;

@Logger
public class Main {
    static final Int TEN = 10;

    static String day(Int n) {
        switch (n) {
            case 1:
            case 7:
                return "weekend";
            case 2, 3, 4, 5, 6:
                return "weekday";
            default:
                return "unknown";
        }
    }

    static String kind(String s) {
        return switch (s) {
            case "a", "e", "i", "o", "u" -> "vowel";
            case null -> "nothing";
            case "y" -> {
                String w = "some";
                yield w + "times";
            }
            default -> "consonant";
        };
    }

    static Int fallthrough(Int n) {
        Int total = 0;
        switch (n) {
            case 1: total += 1;
            case 2: total += 10;
            case 3: { total += 100; break; }
            case TEN: total = -1;
        }
        return total;
    }

    static String chars(Char c) {
        switch (c) {
            case 'a' -> { return "A"; }
            case 'b' -> log.info("{}", "bee");
            default -> { }
        }
        return "?";
    }

    static Int sumArray(Int[] xs) {
        var total = 0;
        for (var x : xs) total += x;
        return total;
    }

    public static void main() {
        // var
        var n = 41;
        n++;
        var words = List.of("x", "y");
        log.info("{}", "var: " + n + " " + words);

        // do-while
        Int i = 0;
        do {
            i += 3;
        } while (i < 10);
        log.info("{}", "do: " + i);
        do i--; while (i > 100);
        log.info("{}", "do once: " + i);

        // labels
        outer:
        for (Int a = 0; a < 5; a++) {
            for (Int b = 0; b < 5; b++) {
                if (b == 3) continue outer;
                if (a == 2) break outer;
                log.info("{}", "pair " + a + " " + b);
            }
        }
        Int found = -1;
        search:
        {
            for (Int k : List.of(4, 8, 15, 16)) {
                if (k % 5 == 0) {
                    found = k;
                    break search;
                }
            }
            log.info("{}", "not reached");
        }
        log.info("{}", "found " + found);
        Int w = 0;
        spin:
        while (true) {
            w++;
            do {
                if (w < 3) continue spin;
                break spin;
            } while (false);
        }
        log.info("{}", "spin " + w);

        // bitwise
        Int bits = 0b1100;
        log.info("{}", "& " + (bits & 0b1010) + " | " + (bits | 0b0011) + " ^ " + (bits ^ 0b0110) + " ~ " + ~bits);
        log.info("{}", "<< " + (1 << 62) + " " + (1 << 64) + " >> " + (-16 >> 2) + " >>> " + (-16 >>> 60));
        Int flags = 1;
        flags |= 4;
        flags <<= 2;
        flags ^= 1;
        flags >>= 1;
        flags &= ~2;
        flags >>>= 1;
        log.info("{}", "flags " + flags);
        Boolean t = true;
        Boolean f = false;
        log.info("{}", "bool " + (t & f) + " " + (t | f) + " " + (t ^ t));
        log.info("{}", "precedence " + (1 + 2 << 1) + " " + ((6 & 3) == 2 ? 1 : 0) + " " + (1 | 2 ^ 3 & 4));

        // switch
        log.info("{}", day(1) + " " + day(3) + " " + day(9));
        log.info("{}", kind("a") + " " + kind("y") + " " + kind("z") + " " + kind(null));
        log.info("{}", "fall " + fallthrough(1) + " " + fallthrough(2) + " " + fallthrough(10) + " " + fallthrough(5));
        log.info("{}", chars('a') + chars('b') + chars('c'));
        Int score = 85;
        String grade = switch (score / 10) {
            case 10, 9 -> "A";
            case 8 -> "B";
            default -> "C";
        };
        log.info("{}", "grade " + grade);
        String none = null;
        try {
            switch (none) {
                case "x" -> log.info("{}", "x");
                default -> log.info("{}", "default");
            }
        } catch (NullPointerException e) {
            log.info("{}", "caught " + e.getMessage());
        }

        // arrays
        Int[] a = new Int[3];
        a[0] = 5;
        a[1] += 2;
        a[2]++;
        log.info("{}", "array " + Arrays.toString(a) + " length " + a.length);
        String[] names = {"ann", "bob"};
        names[1] = names[1].toUpperCase();
        log.info("{}", "names " + Arrays.toString(names) + " " + new String[2][0]);
        Int[][] grid = new Int[2][3];
        grid[1][2] = 7;
        log.info("{}", "grid " + Arrays.deepToString(grid));
        Int[][] jag = {{1}, {2, 3}, {}};
        log.info("{}", "jag " + Arrays.deepToString(jag) + " " + jag[1].length);
        Int[] copy = a;
        copy[0] = 99;
        log.info("{}", "copy " + a[0] + " " + copy[0]);
        log.info("{}", "sum " + sumArray(new Int[]{1, 2, 3, 4}));
        Int[] unsorted = {5, 3, 9, 1};
        Arrays.sort(unsorted);
        log.info("{}", "sorted " + Arrays.toString(unsorted) + " " + Arrays.asList(unsorted));
        log.info("{}", "copyOf " + Arrays.toString(Arrays.copyOf(unsorted, 6)) + " "
                           + Arrays.equals(unsorted, new Int[]{1, 3, 5, 9}));
        Double[] ds = new Double[2];
        Boolean[] bs = new Boolean[1];
        String[] ss = new String[1];
        log.info("{}", "defaults " + ds[0] + " " + bs[0] + " " + ss[0]);
        try {
            a[3] = 1;
        } catch (ArrayIndexOutOfBoundsException e) {
            log.info("{}", "caught " + e.getMessage());
        }
        try {
            Int[] neg = new Int[-1];
        } catch (NegativeArraySizeException e) {
            log.info("{}", "caught " + e.getMessage());
        }
        Int k = 0;
        Int[] order = new Int[3];
        order[k++] = k;
        order[k++] = k;
        log.info("{}", "order " + Arrays.toString(order));
        Int[] c = {1, 2, 3};
        Int j = 0;
        c[j++] += 10;
        c[j++]++;
        grid[0][1] += 5;
        grid[0][1]--;
        Char[] letters = {'a', 'b'};
        letters[1]++;
        log.info("{}", "compound " + Arrays.toString(c) + " " + j + " " + grid[0][1] + " " + Arrays.toString(letters));
        Object o = a;
        log.info("{}", "object " + (o instanceof Int[] ints ? ints.length : -1) + " " + a.equals(a) + " " + a.equals(copy));

        // try-with-resources
        List<String> events = new List<>();
        try (Res r1 = new Res("one", events, false); Res r2 = new Res("two", events, false)) {
            r1.use();
            r2.use();
        } catch (Exception e) {
            log.info("{}", "not reached");
        }
        try (Res r = new Res("bad", events, true)) {
            r.use();
        } catch (Exception e) {
            log.info("{}", "caught " + e.getMessage());
        }
        try (Res r = new Res("both", events, true)) {
            throw new IllegalArgumentException("body failed");
        } catch (Exception e) {
            log.info("{}", "caught " + e.getMessage());
        }
    }
}
