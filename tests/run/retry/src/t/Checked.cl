module t;

import coil.Logger;
import coil.boot.Component;
import coil.boot.Retryable;
import coil.validation.NotBlank;
import coil.validation.Validated;

@Logger
@Component
@Validated
public class Checked {
    private Int tries = 0;

    @Retryable(delay = 0)
    public String save(@NotBlank String text) {
        tries++;
        log.info("save try {}", tries);
        if (tries < 2) {
            throw new IllegalStateException("again");
        }
        return "saved " + text;
    }
}
