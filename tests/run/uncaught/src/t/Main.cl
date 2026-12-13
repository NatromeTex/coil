entry t.Main;

import coil.lang.IOException;

class StartError extends Error {
    public StartError(String message, Throwable cause) { super(message, cause); }
}

public class Main {
    void main() throws IOException {
        try {
            throw new FileNotFoundException("app.db");
        } catch (RuntimeException e) {
            return;
        } catch (IOException e) {
            throw new StartError("cannot start", new IllegalStateException("no database", e));
        }
    }
}
