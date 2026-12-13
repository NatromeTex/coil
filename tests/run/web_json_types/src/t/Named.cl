module t;


public interface Named {
    String getName();

    default String getLabel() { return "<" + getName() + ">"; }
}
