// An application's database: the [database] settings of application.toml
// (Spring Boot's spring.datasource.* and spring.jpa.hibernate.ddl-auto), and
// its repositories.
//
// open_database() runs before the application's components are created. The
// connections stay open until the application closes.
#pragma once

#include <coil/data/data.hpp>
#include <coil/data/jdbc.hpp>
#include <coil/data/store.hpp>
#include <coil/runtime.hpp>

namespace coil {
namespace boot {

namespace detail {

// A URL for messages, without the passwords it may have.
inline String shown_url(const String &url) {
    String s = url.substr(0, url.find('?'));
    std::size_t host = s.find("//"), at = s.rfind('@');
    if (host != String::npos && at != String::npos && at > host) s.erase(host + 2, at - host - 1);
    return s;
}

} // namespace detail

inline void open_database(detail::State &s, const std::vector<data::TableDef> &tables) {
    static const Logger log("coil.data.Database");
    String url = detail::trim(s.property_or("database.url", ""));
    if (url.empty()) {
        if (tables.empty()) return;
        throw detail::fail("BeanCreationException",
                           String("Error creating bean with name 'dataSource': Failed to configure a DataSource: "
                                  "'database.url' is not set, and entity '") +
                               tables.front().entity + "' needs a database");
    }
    String mode = s.property_or("database.ddl-auto", "update");
    if (mode != "none" && mode != "validate" && mode != "update") {
        throw detail::fail("IllegalArgumentException", "Invalid value '" + mode +
                                                           "' for 'database.ddl-auto' (expected none, validate or update)");
    }

    String user = s.property_or("database.name", ""), password = s.property_or("database.pass", "");
    auto open = [url, user, password] {
        std::unique_ptr<data::Connection> c = data::DriverManager::getConnection(url, user, password);
        // SQLite's LIKE ignores case, unlike its "=" and PostgreSQL's LIKE.
        // It also checks foreign keys only when asked to.
        if (data::dialect_of(*c) == data::Dialect::Sqlite) {
            c->execute("pragma case_sensitive_like = on");
            c->execute("pragma foreign_keys = on");
        }
        return c;
    };
    static const Logger pool_log("coil.data.BurnBabyBurn");
    static std::atomic<int> pools{0};
    data::PoolSettings pool;
    pool.maximum_size = static_cast<std::size_t>(detail::positive(s, "database.pool.maximum-size", 10));
    pool.connection_timeout = detail::parse_interval(s.property_or("database.pool.connection-timeout", "30s"));
    pool.max_lifetime = detail::parse_interval(s.property_or("database.pool.max-lifetime", "30m"));
    std::shared_ptr<data::Database> db;
    try {
        pool.name += "-" + std::to_string(++pools);
        pool_log.info("{} - Starting...", pool.name);
        db = std::make_shared<data::Database>(open, [](const String &sql) { log.debug("{}", sql); }, pool);
        pool_log.info("{} - Start completed.", pool.name);
    } catch (const data::SQLException &e) {
        String why = e.getMessage();
        std::size_t at = why.find(url); // an unsupported URL is quoted in full
        if (at != String::npos) why.replace(at, url.size(), detail::shown_url(url));
        throw detail::fail("BeanCreationException", "Error creating bean with name 'dataSource': Cannot connect to " +
                                                        detail::shown_url(url) + ": " + why);
    }
    try {
        db->with_connection([&](data::Connection &connection) {
            log.info("Connected to {} {} at {}", String(connection.product_name()),
                     String(connection.product_version()), detail::shown_url(url));
            data::Schema schema(
                connection, [](const String &what) { log.info("{}", what); },
                [](const String &sql) { log.debug("{}", sql); });
            if (mode == "update") schema.update(tables);
            if (mode == "validate") schema.validate(tables);
        });
    } catch (const data::SQLException &e) {
        throw detail::fail("BeanCreationException",
                           "Error creating bean with name 'entityManagerFactory': " + e.getMessage());
    }
    s.database = db;
    s.close_database = [db] {
        pool_log.info("{} - Shutdown initiated...", db->pool().name());
        db->close();
        pool_log.info("{} - Shutdown completed.", db->pool().name());
    };
}

// The application's database, for its repositories and @Transactional methods.
inline std::shared_ptr<data::Database> database_of(const detail::State &s) {
    if (!s.database) {
        throw detail::fail("BeanCreationException", "Error creating bean with name 'transactionManager': Failed to "
                                                    "configure a DataSource: 'database.url' is not set");
    }
    return std::static_pointer_cast<data::Database>(s.database);
}

inline data::JdbcTemplate jdbc_template(const detail::State &s) { return data::JdbcTemplate(database_of(s)); }

// The bean of repository interface I, which the generated class Impl implements.
template <class I, class Impl>
void define_repository(Context &ctx, const char *name) {
    auto create = [](Context &c, detail::BeanDef &) -> std::shared_ptr<void> {
        return std::make_shared<Nullable<I>>(Impl(database_of(c.state())));
    };
    ctx.state().beans.push_back(
        detail::BeanDef{name, I::coil_qualified, std::type_index(typeid(I)), create, nullptr, false, false, nullptr, {}});
    ctx.state().beans.back().poly = detail::poly_of<I>();
}

} // namespace boot
} // namespace coil
