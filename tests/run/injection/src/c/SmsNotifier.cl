module c;

import coil.boot.Component;

@Component
public class SmsNotifier implements Notifier {
    public String send(String text) {
        return "sms: " + text;
    }
}
