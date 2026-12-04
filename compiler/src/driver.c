#include "coil/driver.h"

#include <stdio.h>
#include <string.h>

#include "coil/common.h"
#include "coil/diag.h"
#include "coil/fs.h"
#include "coil/lexer.h"
#include "coil/parser.h"
#include "coil/source.h"

enum { EXIT_OK = 0, EXIT_COMPILE_ERROR = 1, EXIT_USAGE = 2 };

typedef struct {
    Arena arena;
    Diag diag;
} Ctx;

static void print_usage(FILE *f) {
    fputs("usage: coil <command> [arguments]\n"
          "\n"
          "commands:\n"
          "  build [project-dir]   parse every src/**/*.cl file of a project (default: .)\n"
          "  lex <file.cl>...      print the tokens of each file\n"
          "  parse <file.cl>...    print the syntax tree of each file\n"
          "\n"
          "options:\n"
          "  -h, --help            show this help\n"
          "  -v, --version         show the compiler version\n",
          f);
}

/* Loads and lexes one file. Returns false on I/O or lexical errors. */
static bool lex_file(Ctx *ctx, const char *path, SourceFile *src, TokenList *tokens) {
    int err = source_load(src, &ctx->arena, path);
    if (err) {
        diag_plain(&ctx->diag, DIAG_ERROR, "cannot read '%s': %s", path, strerror(err));
        return false;
    }
    return lex_source(src, &ctx->diag, tokens);
}

static void dump_tokens(const SourceFile *src, const TokenList *tokens) {
    for (size_t i = 0; i < tokens->len; i++) {
        const Token *t = &tokens->items[i];
        printf("%u:%u %s '%.*s'\n", t->line, t->col, token_kind_name(t->kind), (int)t->length,
               src->text + t->offset);
    }
}

static int finish(Ctx *ctx) {
    if (ctx->diag.errors) {
        fprintf(stderr, "coil: %zu error%s\n", ctx->diag.errors, ctx->diag.errors == 1 ? "" : "s");
        return EXIT_COMPILE_ERROR;
    }
    return EXIT_OK;
}

static int cmd_lex(Ctx *ctx, int argc, char **argv) {
    if (argc == 0) {
        diag_plain(&ctx->diag, DIAG_ERROR, "lex: expected at least one file");
        print_usage(stderr);
        return EXIT_USAGE;
    }
    bool io_failed = false;
    for (int i = 0; i < argc; i++) {
        if (argc > 1) printf("== %s\n", argv[i]);
        SourceFile src;
        TokenList tokens = {0};
        if (lex_file(ctx, argv[i], &src, &tokens) || tokens.len > 0) {
            dump_tokens(&src, &tokens);
        } else {
            io_failed = true;
        }
        vec_free(&tokens);
    }
    int code = finish(ctx);
    return io_failed ? EXIT_USAGE : code;
}

/* Loads, lexes and parses one file. Returns false on any error; `*unit` is set
 * only when lexing succeeded (parsing still reports what it can). */
static bool parse_file(Ctx *ctx, const char *path, SourceFile *src, CompilationUnit **unit) {
    TokenList tokens = {0};
    *unit = NULL;
    bool ok = lex_file(ctx, path, src, &tokens);
    if (ok) ok = parse_unit(src, &tokens, &ctx->arena, &ctx->diag, unit);
    vec_free(&tokens);
    return ok;
}

static int cmd_parse(Ctx *ctx, int argc, char **argv) {
    if (argc == 0) {
        diag_plain(&ctx->diag, DIAG_ERROR, "parse: expected at least one file");
        print_usage(stderr);
        return EXIT_USAGE;
    }
    bool io_failed = false;
    for (int i = 0; i < argc; i++) {
        SourceFile src = {0};
        CompilationUnit *unit;
        size_t errors_before = ctx->diag.errors;
        parse_file(ctx, argv[i], &src, &unit);
        if (unit) {
            ast_dump(stdout, unit);
        } else if (ctx->diag.errors > errors_before && src.text == NULL) {
            io_failed = true;
        }
    }
    int code = finish(ctx);
    return io_failed ? EXIT_USAGE : code;
}

static int cmd_build(Ctx *ctx, int argc, char **argv) {
    if (argc > 1) {
        diag_plain(&ctx->diag, DIAG_ERROR, "build: expected at most one project directory");
        print_usage(stderr);
        return EXIT_USAGE;
    }
    const char *project = argc == 1 ? argv[0] : ".";
    char *src_dir = fs_join(project, "src");
    if (!fs_is_dir(src_dir)) {
        diag_plain(&ctx->diag, DIAG_ERROR, "'%s' is not a coil project (no src/ directory)", project);
        free(src_dir);
        return EXIT_USAGE;
    }

    PathList files = {0};
    bool ok = fs_collect_files(src_dir, ".cl", &files, &ctx->diag);
    if (ok && files.len == 0) {
        diag_plain(&ctx->diag, DIAG_ERROR, "no .cl files found under '%s'", src_dir);
        ok = false;
    }
    free(src_dir);
    if (!ok) {
        fs_free_paths(&files);
        finish(ctx);
        return EXIT_USAGE;
    }

    size_t class_count = 0;
    for (size_t i = 0; i < files.len; i++) {
        SourceFile src;
        CompilationUnit *unit;
        parse_file(ctx, files.items[i], &src, &unit);
        if (unit) class_count += unit->class_count;
    }

    int code = finish(ctx);
    if (code == EXIT_OK) {
        printf("coil: parsed %zu file%s (%zu class%s)\n", files.len, files.len == 1 ? "" : "s",
               class_count, class_count == 1 ? "" : "es");
    }
    fs_free_paths(&files);
    return code;
}

int coil_main(int argc, char **argv) {
    Ctx ctx = {0};
    diag_init(&ctx.diag, stderr);

    if (argc < 2) {
        print_usage(stderr);
        return EXIT_USAGE;
    }

    const char *cmd = argv[1];
    int code;
    if (strcmp(cmd, "-h") == 0 || strcmp(cmd, "--help") == 0 || strcmp(cmd, "help") == 0) {
        print_usage(stdout);
        code = EXIT_OK;
    } else if (strcmp(cmd, "-v") == 0 || strcmp(cmd, "--version") == 0) {
        printf("coil %s\n", COIL_VERSION);
        code = EXIT_OK;
    } else if (strcmp(cmd, "lex") == 0) {
        code = cmd_lex(&ctx, argc - 2, argv + 2);
    } else if (strcmp(cmd, "parse") == 0) {
        code = cmd_parse(&ctx, argc - 2, argv + 2);
    } else if (strcmp(cmd, "build") == 0) {
        code = cmd_build(&ctx, argc - 2, argv + 2);
    } else {
        diag_plain(&ctx.diag, DIAG_ERROR, "unknown command '%s'", cmd);
        print_usage(stderr);
        code = EXIT_USAGE;
    }

    arena_free(&ctx.arena);
    return code;
}
