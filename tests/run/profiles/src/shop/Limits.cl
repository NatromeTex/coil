module shop;

import coil.boot.ConfigurationProperties;
import coil.util.Set;
import coil.validation.Max;
import coil.validation.NotNull;
import coil.validation.Validated;

@Validated
@ConfigurationProperties("limits")
public record Limits(@NotNull @Max(5) Int perUser, Set<String> names, Int missing) {}
