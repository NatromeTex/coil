entry g.Main;

import coil.boot.Application;
import coil.boot.Autowired;
import coil.boot.Component;
import coil.boot.Repository;
import coil.boot.Service;
import coil.boot.Value;
import far.Far;

@Application
public class Main {
    @Autowired Repo repo;
    @Autowired Plain plain;
    @Autowired Int number;
    @Autowired static Repo shared;
    @Autowired Repo init = new Repo();
    @Autowired @Value("${x}") String both;
    @Autowired(required = false) Repo arg;
    @Autowired @Autowired Repo twice;
    @Autowired Far far;

    void main() {
        repo = new Repo();
        this.repo = null;
    }
}

@Component
@Service
class Two {}

@Repository
class Repo {
    @Autowired Loop loop;
}

@Component
class Loop {
    @Autowired Repo repo;
}

@Component
class NeedsArgs {
    NeedsArgs(Int x) {}
}

@Component("dup")
class DupA {}

@Service("dup")
class DupB {}

class Plain {
    @Autowired Repo repo;
}

@Autowired
class OnClass {}

@Component(name = "x")
class BadArg {}
