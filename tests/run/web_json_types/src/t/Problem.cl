module t;


public class Problem extends RuntimeException {
    public Int code;

    public Problem(String message, Int code) {
        super(message);
        this.code = code;
    }
}
