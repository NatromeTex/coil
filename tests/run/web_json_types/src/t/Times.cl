module t;

import coil.Getter;
import coil.Setter;
import coil.util.Date;
import coil.util.DateTime;
import coil.util.Duration;
import coil.util.Instant;
import coil.util.List;
import coil.util.Map;
import coil.util.UUID;

@Getter
@Setter
public class Times {
    private Date day;
    private DateTime local;
    private Instant instant;
    private Duration length;
    private UUID id;
    private List<Date> days;
    private Map<String, Instant> named;
}
