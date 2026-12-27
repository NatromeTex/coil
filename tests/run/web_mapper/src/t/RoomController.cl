module t;

import coil.boot.Autowired;
import coil.json.JsonNode;
import coil.json.ObjectMapper;
import coil.json.ObjectNode;
import coil.web.ExceptionHandler;
import coil.web.RequestBody;
import coil.web.RestController;
import coil.web.httpMethod.Get;
import coil.web.httpMethod.Post;

@RestController
public class RoomController {
    @Autowired ObjectMapper mapper;
    @Autowired RoomService rooms;

    @Post("/rooms")
    Room room(@RequestBody String body) throws JsonProcessingException {
        return rooms.parse(body);
    }

    @Post("/echo")
    JsonNode echo(@RequestBody JsonNode body) {
        return body;
    }

    @Post("/type")
    String type(@RequestBody ObjectNode message) {
        return message.path("type").asText("none");
    }

    @Get("/state")
    ObjectNode state() throws JsonProcessingException {
        ObjectNode state = mapper.createObjectNode();
        state.put("type", "state");
        state.set("room", mapper.readTree(mapper.writeValueAsString(rooms.parse("{\"name\":\"den\",\"size\":2}"))));
        return state;
    }

    @ExceptionHandler(JsonProcessingException.class)
    String bad(JsonProcessingException e) {
        return "bad JSON: " + e.getMessage();
    }
}
