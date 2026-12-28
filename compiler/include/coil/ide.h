#ifndef COIL_IDE_H
#define COIL_IDE_H

#include "coil/common.h"
#include "coil/diag.h"

/* What an editor asks about a project's code: lsp.c answers it with these.
 * Offsets are in bytes, into IdeFile.text. Nothing here reads or writes files,
 * or prints: messages go to the given Diag, which should have a sink. */

/* One of a project's .cl files, as the editor has it. */
typedef struct {
    const char *path;     /* for messages */
    const char *rel_path; /* relative to the project's src/, '/'-separated */
    const char *text;     /* without a byte order mark */
    size_t len;
    bool is_test;         /* relative to its test/, instead */
} IdeFile;

/* A checked project. It keeps copies of what it needs of the files. */
typedef struct IdeSnapshot IdeSnapshot;

/* Checks a project, also one with syntax errors: the parts that parse are
 * still checked, but in a file with syntax errors only those are reported.
 * SourceFile.path in messages is IdeFile.path. */
IdeSnapshot *ide_analyze(const IdeFile *files, size_t count, Diag *diag);
void ide_free(IdeSnapshot *snap);

/* The strings in the results below belong to the snapshot or the result. */

typedef struct {
    size_t offset, length; /* the name it is about */
    const char *code;      /* a declaration, in Coil: "String getName()" */
    const char *note;      /* plain text such as "in class shop.User"; or NULL */
} IdeHover;

typedef struct {
    size_t file; /* index into the files */
    size_t offset, length; /* the declared name */
} IdeLocation;

/* False: nothing to say about what is at `offset`. */
bool ide_hover(IdeSnapshot *snap, size_t file, size_t offset, IdeHover *out);
/* False: no declaration, or it is in the library. */
bool ide_definition(IdeSnapshot *snap, size_t file, size_t offset, IdeLocation *out);

typedef enum {
    IDE_KEYWORD,
    IDE_VARIABLE, /* a local or parameter */
    IDE_FIELD,
    IDE_METHOD,
    IDE_CONSTRUCTOR,
    IDE_CLASS,
    IDE_INTERFACE,
    IDE_ENUM,
    IDE_ENUM_CONSTANT,
    IDE_ANNOTATION,
    IDE_PACKAGE,
} IdeItemKind;

typedef struct {
    IdeItemKind kind;
    const char *label;  /* "getName" */
    const char *params; /* methods: "(Int id)", shown after the label; or NULL */
    const char *type;   /* a result or variable's type, a class's package; or NULL */
    const char *insert; /* what to insert. As an LSP snippet: "$0" and "${1:x}" are cursor
                         * positions, and a literal '$', '}' or '\' has a '\' before it */
    const char *import; /* text to insert at IdeCompletions.import_offset; or NULL */
    unsigned rank;      /* lower comes first */
} IdeItem;

typedef struct {
    size_t offset, length; /* what an item replaces: the identifier around the cursor */
    size_t import_offset;
    const IdeItem *items;
    size_t count;
    Arena arena;
} IdeCompletions;

/* Never NULL; there may be no items. All that fit the place are listed, not
 * only those that start with what is typed: the editor filters. */
IdeCompletions *ide_complete(const IdeFile *files, size_t count, size_t file, size_t offset);
void ide_free_completions(IdeCompletions *c);

typedef struct {
    size_t start, end; /* a parameter's bytes in the label */
} IdeParam;

typedef struct {
    const char *label; /* "void setName(String name)" */
    const IdeParam *params;
    size_t param_count;
} IdeSignature;

typedef struct {
    const IdeSignature *items; /* the overloads */
    size_t count;
    size_t active;       /* the one that fits the arguments so far */
    size_t active_param;
    Arena arena;
} IdeSignatures;

/* The call that `offset` is in the arguments of. NULL: none. */
IdeSignatures *ide_signatures(const IdeFile *files, size_t count, size_t file, size_t offset);
void ide_free_signatures(IdeSignatures *s);

#endif
