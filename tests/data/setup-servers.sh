#!/usr/bin/env bash
# Prepares local PostgreSQL and MySQL servers for coil.data's driver tests:
# starts them, and creates database coil_test owned by user coil (password
# coil). Run as root inside WSL/Linux, once (it is safe to run again):
#   wsl -u root bash tests/data/setup-servers.sh
# MySQL's user authenticates with caching_sha2_password (MySQL 8's default),
# so the tests exercise its RSA full-authentication path after a restart.
set -euo pipefail

service postgresql start
service mysql start

su postgres -c "psql -v ON_ERROR_STOP=1 -q" <<'SQL'
DO $$
BEGIN
    IF NOT EXISTS (SELECT FROM pg_roles WHERE rolname = 'coil') THEN
        CREATE ROLE coil LOGIN PASSWORD 'coil';
    ELSE
        ALTER ROLE coil PASSWORD 'coil';
    END IF;
END
$$;
SQL
if ! su postgres -c "psql -tAc \"SELECT 1 FROM pg_database WHERE datname = 'coil_test'\"" | grep -q 1; then
    su postgres -c "createdb -O coil coil_test"
fi

mysql -u root <<'SQL'
CREATE DATABASE IF NOT EXISTS coil_test;
CREATE USER IF NOT EXISTS 'coil'@'localhost' IDENTIFIED WITH caching_sha2_password BY 'coil';
CREATE USER IF NOT EXISTS 'coil'@'127.0.0.1' IDENTIFIED WITH caching_sha2_password BY 'coil';
GRANT ALL PRIVILEGES ON coil_test.* TO 'coil'@'localhost';
GRANT ALL PRIVILEGES ON coil_test.* TO 'coil'@'127.0.0.1';
FLUSH PRIVILEGES;
SQL

echo "PostgreSQL and MySQL are ready: database coil_test, user coil / coil"
