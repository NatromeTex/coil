module t;

import coil.boot.Autowired;
import coil.boot.Service;
import coil.json.ObjectMapper;

// Uses the ObjectMapper through constructor injection.
@Service
public class RoomService {
    private final ObjectMapper mapper;

    @Autowired
    public RoomService(ObjectMapper mapper) {
        this.mapper = mapper;
    }

    public Room parse(String text) throws JsonProcessingException {
        return mapper.readValue(text, Room.class);
    }
}
