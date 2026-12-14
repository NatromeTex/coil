module p;

import coil.boot.Autowired;
import coil.web.httpMethod.Get;
import coil.web.httpMethod.Post;
import coil.web.RestController;

@RestController
public class Api {
    @Autowired
    Meeting meeting;
    @Autowired
    Bank bank;
    @Autowired
    Accounts accounts;

    // Answers when 20 requests are here: never, if one waits for another to end.
    @Get("/meet")
    String meet() {
        meeting.arrive();
        while (meeting.count() < 20) {
        }
        return "met";
    }

    @Get("/met")
    String met() {
        return meeting.count() + " " + meeting.recorded();
    }

    @Post("/add")
    void add() {
        Totals.add(1);
    }

    @Get("/total")
    Int total() {
        return Totals.get();
    }

    @Post("/transfer")
    String transfer() {
        try {
            bank.transfer();
            return "ok";
        } catch (IllegalStateException e) {
            return e.getMessage();
        }
    }

    @Get("/balances")
    String balances() {
        return bank.balances();
    }

    @Get("/read")
    Int read() {
        return accounts.findAll().size();
    }
}
