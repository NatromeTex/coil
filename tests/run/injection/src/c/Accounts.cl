module c;

import coil.boot.Service;
import coil.security.PasswordEncoder;

@Service
public class Accounts {
    private final PasswordEncoder encoder;

    public Accounts(PasswordEncoder encoder) {
        this.encoder = encoder;
    }

    public String hash(String password) {
        return encoder.encode(password);
    }

    public Boolean check(String password, String hash) {
        return encoder.matches(password, hash);
    }
}
