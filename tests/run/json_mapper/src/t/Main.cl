entry t.Main;

import coil.Logger;
import coil.json.ArrayNode;
import coil.json.JsonNode;
import coil.json.ObjectMapper;
import coil.json.ObjectNode;
import coil.json.TypeReference;
import coil.util.Date;
import coil.util.List;
import coil.util.Map;
import coil.util.UUID;

// coil.json.ObjectMapper in a program without a web server or an application.
@Logger
public class Main {
    static void main() throws Exception {
        ObjectMapper mapper = new ObjectMapper();

        Movie movie = new Movie();
        movie.setTitle("Heat \"1995\"");
        movie.setYear(1995);
        movie.setTags(List.of("crime", "drama"));
        movie.released = Date.of(1995, 12, 15);
        movie.genre = Genre.CRIME;
        String json = mapper.writeValueAsString(movie);
        log.info("{}", json);
        log.info("{}", mapper.writerWithDefaultPrettyPrinter().writeValueAsString(movie));
        Movie back = mapper.readValue(json, Movie.class);
        log.info("{}", back.getTitle() + " " + back.getYear() + " " + back.released + " " + back.genre);

        // Records, hierarchies, unknown properties, nulls and coercion.
        Point p = mapper.readValue("{\"x\":\"3\",\"y\":4.9,\"z\":0,\"label\":null}", Point.class);
        log.info("{}", p);
        Shape shape = new Circle("red", 2.5);
        log.info("{}", mapper.writeValueAsString(shape));
        log.info("{}", mapper.writeValueAsString(null) + " " + mapper.writeValueAsString("a\tb") + " "
                + mapper.writeValueAsString(List.of(p, p)));
        String none = mapper.readValue("null", String.class);
        log.info("{}", none);
        log.info("{}", mapper.readValue("7", Int.class) + mapper.readValue("\"x\"", String.class));
        UUID id = mapper.readValue("\"123e4567-e89b-12d3-a456-426614174000\"", UUID.class);
        log.info("{}", id);

        // Generic targets.
        List<Movie> movies = mapper.readValue("[" + json + ",{\"title\":\"Ran\"}]", new TypeReference<List<Movie>>() {});
        log.info("{}", movies.size() + " " + movies.get(1).getTitle() + " " + movies.get(1).getTags());
        Map<String, String> names = mapper.readValue("{\"a\":\"1\",\"b\":2,\"a\":true}",
                new TypeReference<Map<String, String>>() {});
        log.info("{}", names);
        Box<Movie> box = mapper.readValue("{\"items\":[{\"year\":1}]}", new TypeReference<Box<Movie>>() {});
        log.info("{}", box.items.get(0).getYear() + " " + mapper.writeValueAsString(box));

        tree(mapper);
        build(mapper);
        failures(mapper);
    }

    static void tree(ObjectMapper mapper) throws Exception {
        JsonNode root = mapper.readTree(
                "{\"type\":\"join\",\"n\":3,\"d\":1.5,\"ok\":true,\"no\":null,\"list\":[1,\"2\",{}],\"n\":4}");
        log.info("{}", root);
        log.info("{}", root.size() + " " + root.fieldNames());
        log.info("{}", root.get("type").asText() + " " + root.get("n").asInt() + " " + root.get("d").asDouble()
                + " " + root.get("ok").asBoolean());
        log.info("{}", root.get("missing"));
        log.info("{}", root.has("no") + " " + root.get("no").isNull() + " " + root.get("no").asText() + " "
                + root.get("no").asText("dflt") + " " + root.get("no").asInt(9));
        JsonNode gone = root.path("a").path("b").path(3);
        log.info("{}", gone.isMissingNode() + " [" + gone.asText() + "] " + gone.asInt(5) + " " + gone.asText("x"));
        log.info("{}", root.path("list").get(1).asInt() + " " + root.path("list").get(9) + " "
                + root.path("type").asInt(7) + " " + root.path("list").elements());
        log.info("{}", root.isObject() + " " + root.get("list").isArray() + " " + root.get("type").isTextual()
                + " " + root.get("n").isNumber() + " " + root.get("ok").isBoolean());
        log.info("{}", root.equals(mapper.readTree(root.toString())));
        log.info("{}", root.toPrettyString());
        log.info("{}", mapper.readTree("[]").toPrettyString() + mapper.readTree("  ").isMissingNode());
        Message m = mapper.readValue("{\"kind\":\"a\",\"data\":{\"x\":[1]}}", Message.class);
        log.info("{}", m.kind + " " + m.data.get("x") + " " + mapper.writeValueAsString(m));
        Point p = mapper.treeToValue(mapper.readTree("{\"x\":1,\"y\":2}"), Point.class);
        log.info("{}", p);
        log.info("{}", mapper.valueToTree(p).get("x").asInt() + 1);
    }

    static void build(ObjectMapper mapper) throws Exception {
        ObjectNode msg = mapper.createObjectNode();
        msg.put("type", "state");
        msg.put("seq", 1);
        msg.put("at", 2.5);
        msg.put("paused", false);
        msg.put("seq", 2);
        msg.putNull("by");
        ArrayNode peers = mapper.createArrayNode();
        peers.add("ann");
        peers.add(2);
        peers.add(true);
        peers.addNull();
        peers.add(mapper.createObjectNode());
        msg.set("peers", peers);
        // A copy: changing one leaves the other.
        ObjectNode copy = msg;
        JsonNode view = msg;
        copy.remove("paused");
        msg.put("type", "other");
        peers.remove(0);
        log.info("{}", msg);
        log.info("{}", copy);
        log.info("{}", view);
        log.info("{}", peers);
        log.info("{}", mapper.writeValueAsString(msg));
    }

    static void failures(ObjectMapper mapper) {
        String[] bad = {"", "{", "{\"year\": }", "[1,2", "{\"title\":\"x\"} extra", "{\n  \"year\": \"soon\"\n}",
                "{\"tags\": 5}", "\"text\"", "{\"title\": \"a\"b}", "\"unterminated"};
        for (String text : bad) {
            try {
                mapper.readValue(text, Movie.class);
                log.info("{}", "read " + text);
            } catch (JsonProcessingException e) {
                log.info("{}", e.getMessage());
            }
        }
        String deep = "[";
        for (Int i = 0; i < 12; i++) {
            deep = deep + deep;
        }
        try {
            mapper.readTree(deep);
        } catch (IOException e) {
            log.info("{}", e);
        }
        try {
            mapper.readValue("{\"x\":-1,\"y\":0}", Point.class);
        } catch (Exception e) {
            log.info("{}", e.getMessage());
        }
        try {
            String longText = "abcdefghij";
            for (Int i = 0; i < 8; i++) {
                longText = longText + longText;
            }
            mapper.readValue("\"" + longText + "\"", Int.class);
        } catch (JsonProcessingException e) {
            log.info("{}", e.getMessage().length() < 500);
        }
        try {
            Pair<String, Int> pair = mapper.readValue("{\"first\":\"a\",\"second\":2}", new TypeReference<Pair<String, Int>>() {});
            log.info("{} {}", pair, mapper.writeValueAsString(pair));
        } catch (JsonProcessingException e) {
            log.info("{}", e);
        }
        try {
            mapper.readValue(null, Movie.class);
        } catch (Exception e) {
            log.info("{}", e);
        }
    }
}
