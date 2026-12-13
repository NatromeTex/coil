module shop;

import coil.data.CrudRepository;
import coil.util.Iterable;
import coil.util.List;
import coil.util.Optional;
import shop.data.Country;

// Not a component: a repository in memory, as a test might have.
public class FakeCountries implements CrudRepository<Country, String> {
    private List<Country> all = new List<>();

    public Country save(Country c) { all.add(c); return c; }
    public List<Country> saveAll(Iterable<Country> cs) {
        for (Country c : cs) save(c);
        return all;
    }
    public Optional<Country> findById(String id) {
        for (Country c : all) if (c.code.equals(id)) return Optional.of(c);
        return Optional.empty();
    }
    public Boolean existsById(String id) { return findById(id).isPresent(); }
    public List<Country> findAll() { return all; }
    public List<Country> findAllById(Iterable<String> ids) { return all; }
    public Int count() { return all.size(); }
    public void deleteById(String id) { all.removeIf(c -> c.code.equals(id)); }
    public void delete(Country c) { deleteById(c.code); }
    public void deleteAllById(Iterable<String> ids) { for (String id : ids) deleteById(id); }
    public void deleteAll(Iterable<Country> cs) { for (Country c : cs) delete(c); }
    public void deleteAll() { all.clear(); }
}
