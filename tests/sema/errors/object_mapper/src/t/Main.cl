entry t.Main;

import coil.boot.Component;
import coil.json.ObjectMapper;
import coil.json.TypeReference;
import coil.util.List;
import coil.util.Map;

public class Main {
    static void main() {
        ObjectMapper mapper = new ObjectMapper();
        Helper a = mapper.readValue("{}", Helper.class);
        List<Helper> b = mapper.readValue("[]", new TypeReference<List<Helper>>() {});
        Map<Movie, Int> c = mapper.readValue("{}", new TypeReference<Map<Movie, Int>>() {});
        Box d = mapper.readValue("{}", Box.class);
        mapper.readTree("{}").put("a", 1);
        TypeReference<Int> e = new TypeReference<Int>();
    }

    static String write() {
        return new ObjectMapper().writeValueAsString(1);
    }
}
