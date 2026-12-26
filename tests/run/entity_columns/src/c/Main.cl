entry c.Main;

import coil.Logger;
import coil.boot.Application;
import coil.boot.Autowired;
import coil.boot.CoilApplication;
import coil.boot.PostConstruct;
import coil.data.JdbcTemplate;
import coil.data.Sort;
import coil.util.DateTime;
import coil.util.List;
import coil.util.Map;

@Logger
@Application
public class Main {
    @Autowired
    private JdbcTemplate jdbc;
    @Autowired
    private ShopRepository shops;
    @Autowired
    private VisitRepository visits;

    static void show(String what, List<Shop> found) {
        String s = "";
        for (Shop shop : found) s = s + " " + shop.getName();
        log.info(what + ":" + s);
    }

    @PostConstruct
    void run() {
        Shop a = new Shop("bakery");
        a.setCreated(DateTime.of(2026, 5, 1, 10, 30));
        a.setAddress(new Address("Oslo", "Main 1", new Point(59.9, 10.7)));
        a.setTags(List.of("bread", "it's \"good\" \\ é"));
        Map<String, Int> stock = new Map<String, Int>();
        stock.put("rolls", 12);
        a.setStock(stock);
        Extra e = new Extra("open late", List.of(1, 2));
        e.setAt(new Point(1.5, 2.5));
        a.setExtra(e);
        a = shops.save(a);

        Shop b = new Shop("books");
        b.setAddress(new Address("Bergen", null, null));
        b.setBilling(new Address(null, null, new Point(60.4, null)));
        b = shops.save(b);
        Shop none = shops.save(new Shop("nothing"));

        Shop x = shops.findById(a.getId()).get();
        log.info(x.getName() + " " + x.getCreated() + " | " + x.getAddress() + " | " + x.getBilling());
        log.info(x.getTags() + " " + x.getTags().get(1).length() + " " + x.getStock().get("rolls") + " " +
                 x.getExtra().getNote() + " " + x.getExtra().getSizes() + " " + x.getExtra().getAt());
        Shop y = shops.findById(b.getId()).get();
        log.info(y.getAddress() + " | " + y.getBilling() + " | " + y.getTags() + " " + y.getExtra());
        Shop z = shops.findById(none.getId()).get();
        log.info(z.getAddress() + " " + z.getBilling());

        show("in Oslo", shops.findByAddressCity("Oslo"));
        show("either", shops.findByAddress_CityOrBillingAtLatGreaterThan("Oslo", 60.0));
        show("no tags", shops.findByTagsIsNull());
        show("extra", shops.findByExtraIsNotNullOrderByAddressCityDesc());
        show("sorted", shops.findByAddressCityIsNotNull(Sort.by("address.city")));

        x.setAddress(null);
        x.getTags().add("cake");
        x.setExtra(null);
        shops.save(x);
        x = shops.findById(x.getId()).get();
        log.info(x.getAddress() + " " + x.getTags().size() + " " + x.getExtra());

        x.setAddress(new Address("Oslo", "Side 2", new Point(null, 5.0)));
        shops.save(x);
        visits.save(new Visit(x));
        visits.save(new Visit(b));
        log.info("visits " + visits.findByShopAddressCity("Oslo").size() + " " +
                 visits.findByShop_Address_At_LonLessThan(6.0).get(0).getShop().getAddress());
        // run.sh also runs this on PostgreSQL and MySQL
        for (String table : List.of("visit", "shop")) jdbc.execute("drop table " + table);
    }

    static void main() {
        CoilApplication.run(Main.class);
    }
}
