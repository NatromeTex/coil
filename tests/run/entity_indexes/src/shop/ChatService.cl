module shop;

import coil.boot.Autowired;
import coil.boot.Service;
import coil.data.Transactional;

@Service
public class ChatService {
    @Autowired
    private ChatRepository chats;

    @Transactional
    public void open(User a, User b, User c) {
        add(a, c);
        add(a, b); // there is one already
    }

    void add(User a, User b) {
        Chat chat = new Chat();
        chat.setUserA(a);
        chat.setUserB(b);
        chats.save(chat);
    }
}
