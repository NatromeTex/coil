module p;

import coil.boot.Autowired;
import coil.boot.PostConstruct;
import coil.boot.Service;
import coil.data.Transactional;

@Service
public class Bank {
    @Autowired
    Accounts accounts;

    private Int transfers = 0;

    @PostConstruct
    void open() {
        accounts.save(new Account(1, 1000));
        accounts.save(new Account(2, 1000));
    }

    // Every third one fails halfway, and is rolled back.
    @Transactional
    public Int transfer() {
        transfers++;
        accounts.change(1, -10);
        if (transfers % 3 == 0) throw new IllegalStateException("no luck");
        accounts.change(2, 10);
        return transfers;
    }

    public String balances() {
        return accounts.findById(1).get().balance + " " + accounts.findById(2).get().balance;
    }
}
