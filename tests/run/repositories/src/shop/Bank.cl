module shop;

import coil.Logger;
import coil.boot.Autowired;
import coil.boot.Service;
import coil.data.Transactional;
import shop.data.Country;
import shop.data.CountryRepository;

@Logger
@Service
@Transactional
public class Bank {
    @Autowired
    private CountryRepository countries;

    public void addThenFail(String code) {
        countries.save(new Country(code, "x"));
        throw new IllegalStateException("after " + code);
    }

    // A checked exception does not roll back.
    public void addThenChecked(String code) throws OutOfStock {
        countries.save(new Country(code, "x"));
        throw new OutOfStock("after " + code);
    }

    public Int addAndCount(String code) {
        countries.save(new Country(code, "x"));
        return countries.count();
    }

    // Joins this method's transaction, which can then only roll back.
    public void nested() {
        countries.save(new Country("N1", "x"));
        try {
            addThenFail("N2");
        } catch (IllegalStateException e) {
            log.info("  caught " + e.getMessage());
        }
    }

    @Transactional(readOnly = true)
    public Boolean has(String code) { return countries.existsById(code); }
}
