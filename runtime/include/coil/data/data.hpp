// coil.data: database access. This header is the driver layer
// (java.sql.DriverManager); DataSource, JdbcTemplate and repositories build
// on it. Programs that include it link the vendored SQLite object.
#pragma once

#include <coil/data/driver.hpp>
#include <coil/data/mysql.hpp>
#include <coil/data/postgres.hpp>
#include <coil/data/sqlite.hpp>

namespace coil {
namespace data {

class DriverManager {
public:
    // Opens a connection for a JDBC URL. Credentials given here win over
    // `user` / `password` URL parameters. Throws SQLException: 08001 for an
    // unknown scheme or an unreachable server, 28P01 / 28000 (PostgreSQL) or
    // MySQL's 28000 for bad credentials.
    static std::unique_ptr<Connection> getConnection(const std::string &url, const std::string &user = "",
                                                     const std::string &password = "") {
        DataSourceUrl u = parse_url(url);
        if (u.scheme == "sqlite") return std::make_unique<SqliteConnection>(u);
        if (u.scheme == "postgresql") return std::make_unique<PostgresConnection>(u, user, password);
        return std::make_unique<MysqlConnection>(u, user, password);
    }
};

} // namespace data
} // namespace coil
