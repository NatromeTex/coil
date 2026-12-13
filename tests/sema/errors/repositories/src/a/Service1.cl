module a;

import coil.boot.Autowired;
import coil.boot.Service;
import coil.data.Param;
import coil.data.Query;
import coil.data.Transactional;
import coil.util.Optional;

@Service
public class Service1 {
    @Autowired
    private Plain plain;
    @Autowired
    private PersonRepository people;

    @Transactional
    static void fixed() {}

    @Transactional(propagation = 1)
    void newOne(@Param("x") Int x) {}

    @Query(value = "select 1", nativeQuery = true)
    Int one() { return 1; }

    void missing() {
        people.findById(1).orElseThrow(() -> new Gone());
        people.findById(1).orElseThrow(() -> "text");
        people.findByNme("x", 1);
    }
}
