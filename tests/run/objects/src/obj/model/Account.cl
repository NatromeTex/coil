module obj.model;

import coil.AccessLevel;
import coil.Getter;
import coil.Setter;

// Field-level accessors, access levels, Boolean getters, a blank final set
// by every constructor, and a hand-written method that wins over Lombok's.
public class Account {
    @Getter private final String owner;
    @Getter @Setter private Int balance = 0;
    @Getter @Setter private Boolean active = true;
    @Getter private Boolean isLocked = false;
    @Getter(AccessLevel.PRIVATE) private String secret = "s3cret";
    @Setter(AccessLevel.NONE) @Getter private Int audits = 0;
    @Getter static Int created = 0;

    public Account(String owner) {
        this.owner = owner;
        created = created + 1;
    }

    public Account(String owner, Int balance) {
        this.owner = owner;
        this.balance = balance;
        created = created + 1;
    }

    // Hand-written: @Getter does not generate another getBalance.
    public Int getBalance() {
        audits = audits + 1;
        return balance;
    }

    public String peek() {
        return getSecret();
    }
}
