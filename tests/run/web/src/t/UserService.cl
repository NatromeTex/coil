module t;

import coil.boot.Service;
import coil.util.List;
import coil.util.Map;

@Service
public class UserService {
    Map<Int, User> users = new Map<>();
    Int next = 1;

    public User add(String name, Int age) {
        User u = new User(next, name, age);
        users.put(next, u);
        next = next + 1;
        return u;
    }

    public User find(Int id) {
        return users.get(id);
    }

    public List<User> all() {
        return new List<>(users.values());
    }

    public Boolean remove(Int id) {
        return users.remove(id) != null;
    }

    public Int count() {
        return users.size();
    }
}
