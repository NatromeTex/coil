module v;

import coil.boot.Component;
import coil.util.List;
import coil.util.Set;
import coil.validation.DecimalMax;
import coil.validation.Max;
import coil.validation.Min;
import coil.validation.NegativeOrZero;
import coil.validation.NotEmpty;
import coil.validation.NotNull;
import coil.validation.Null;
import coil.validation.Positive;
import coil.validation.Size;
import coil.validation.Valid;
import coil.validation.Validated;

/* Each object's own class is checked, whatever the variable's type is. */
public class Shapes {
    public interface Shape {}
    public static abstract class Named implements Shape {
        @NotEmpty
        protected String label;
    }
    public static class Circle extends Named {
        @Positive
        private Double radius;
        public Circle(String label, Double radius) { this.label = label; this.radius = radius; }
    }
    public static class Plain implements Shape {
        @Null
        public Int extra = 3;
    }
    public static class Box<T> {
        @NotNull
        public T value;
        @Valid
        public List<Shape> shapes;
        @NegativeOrZero @DecimalMax("-0.5")
        public Double below = 0.0;
    }

    @Component
    @Validated
    public static class Checker {
        public String box(@Valid Box<Int> box) { return "box"; }
        public Int sum(@NotNull @Min(-1) Int a, @Max(5) Int b) { return b == null ? a : a + b; }
        public Int count(@Size(min = 1) Set<String> names, @Size(max = 2) Int[] numbers) {
            return names.size() + numbers.length;
        }
        Int hidden(Int a) { return a; }
    }
}
