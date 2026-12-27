module t;

import coil.validation.NotBlank;

public record Meta(@NotBlank String title, Int year) {}
