module c;

import coil.boot.Component;
import coil.boot.Primary;

@Component
@Primary
public class MailNotifier implements Notifier {
    public String send(String text) {
        return "mail: " + text;
    }
}
