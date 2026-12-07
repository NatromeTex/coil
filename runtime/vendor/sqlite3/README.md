# SQLite (vendored)

The SQLite amalgamation, public domain, from https://sqlite.org/download.html.

- Version: 3.55.0 (`sqlite-amalgamation-3550000.zip`)
- SHA3-256 of the zip: `d1ae05ff834bde94ce8d795034d3727ea12fae09711b96703539ba580b824214`
- Files: `sqlite3.c`, `sqlite3.h`, unmodified.

coil.data's SQLite driver (`runtime/include/coil/data/sqlite.hpp`) uses it. `sqlite3.c` is
compiled once with the C compiler, and the object is cached. Programs that use coil.data
link it. To upgrade, replace both files and update this note.
