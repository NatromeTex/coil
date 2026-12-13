module t;

import coil.Getter;
import coil.Setter;

@Getter
@Setter
public class Box<T> {
    private T value;
    public T other;
}
