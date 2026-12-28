module shop.items;

import coil.boot.Component;
import coil.Logger;

@Logger
@Component
public class Mailer {
    private Int sent = 0;

    public Boolean send(String to, String text) {
        log.info("sending to {}: {}", to, text);
        sent = sent + 1;
        return true;
    }

    public Int getSent() { return sent; }
}
