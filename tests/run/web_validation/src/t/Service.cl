module t;

import coil.boot.Component;
import coil.validation.NotBlank;
import coil.validation.Size;
import coil.validation.Valid;
import coil.validation.Validated;

@Component
@Validated
public class Service {
    public String greet(@NotBlank String name, @Size(max = 3) String title) { return title + " " + name; }
    public String move(@Valid Address address) { return address.street(); }
}
