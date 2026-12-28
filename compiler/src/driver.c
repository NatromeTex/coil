#include "coil/driver.h"

#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "coil/codegen.h"
#include "coil/common.h"
#include "coil/config.h"
#include "coil/diag.h"
#include "coil/fs.h"
#include "coil/ide.h"
#include "coil/init.h"
#include "coil/lexer.h"
#include "coil/lsp.h"
#include "coil/parser.h"
#include "coil/sema.h"
#include "coil/source.h"
#include "coil/toolchain.h"

enum { EXIT_OK = 0, EXIT_COMPILE_ERROR = 1, EXIT_USAGE = 2 };

typedef struct {
    Arena arena;
    Diag diag;
} Ctx;

static void print_usage(FILE *f) {
    fputs("usage: coil <command> [arguments]\n"
          "\n"
          "commands:\n"
          "  init [dir] [--web] [--no-git]\n"
          "                        create a project in <dir>, and a git repository for it\n"
          "                        (--web: with a web server; --no-git, -ng: no repository)\n"
          "  build [dir] [--emit-cpp]\n"
          "                        compile a project to a native binary in <dir>/build/\n"
          "                        (--emit-cpp: stop after writing build/gen/<name>.cpp)\n"
          "  run [dir] [-- args]   build a project, then run it\n"
          "  test [dir] [--tests <text>]\n"
          "                        run the tests under <dir>/test/ (--tests: those whose name,\n"
          "                        <package>.<Class>.<method>, contains the text)\n"
          "  check [dir]           parse and type-check a project and its tests without building\n"
          "  lsp                   serve an editor (Language Server Protocol, on stdin and stdout)\n"
          "  lex <file.cl>...      print the tokens of each file\n"
          "  parse <file.cl>...    print the syntax tree of each file\n"
          "\n"
          "environment:\n"
#ifdef COIL_BUNDLED_LLVM
          "  CXX                   C++ compiler to use (default: the bundled Clang)\n"
#else
          "  CXX                   C++ compiler to use (default: g++)\n"
#endif
#if defined(COIL_BUNDLED_LLVM) && defined(__linux__)
          "  COIL_LIBC             glibc or musl (default: glibc if its headers are installed)\n"
#endif
          "  COIL_CXXFLAGS         extra flags for the C++ compiler\n"
          "  COIL_RUNTIME          runtime directory (default: <coil binary>/../runtime)\n"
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
        print_tag(stderr, TAG_ERROR);
        fprintf(stderr, "%zu error%s\n", ctx->diag.errors, ctx->diag.errors == 1 ? "" : "s");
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

/* ---- Projects ------------------------------------------------------------- */

typedef struct {
    const char *dir;
    AppConfig config;
    ConfigProfile *profiles; /* application-<profile>.toml */
    size_t profile_count;
    Program program;
    size_t file_count;
} Project;

/* The project's application-<profile>.toml files. */
static bool load_profiles(Ctx *ctx, Project *proj) {
    PathList files = {0};
    bool ok = fs_list_files(proj->dir, ".toml", &files, &ctx->diag);
    proj->profiles = arena_alloc(&ctx->arena, (files.len + 1) * sizeof *proj->profiles);
    for (size_t i = 0; i < files.len; i++) {
        char *name = config_profile_of(fs_basename(files.items[i]));
        if (!name) continue;
        AppConfig config;
        ok = config_load(arena_strdup(&ctx->arena, files.items[i]), &ctx->arena, &ctx->diag, &config) && ok;
        ConfigProfile p = {arena_strdup(&ctx->arena, name), config.props, config.prop_count};
        proj->profiles[proj->profile_count++] = p;
        free(name);
    }
    fs_free_paths(&files);
    return ok;
}

/* Loads application.toml, parses every .cl file under src/, and under test/ if
 * `tests`, and runs sema. Returns an exit code. */
static int load_project(Ctx *ctx, const char *dir, Project *proj, bool tests) {
    memset(proj, 0, sizeof *proj);
    proj->dir = dir;
    char *src_dir = fs_join(dir, "src");
    char *test_dir = fs_join(dir, "test");
    char *toml = fs_join(dir, "application.toml");
    int code = EXIT_OK;
    PathList files = {0};

    if (!fs_is_dir(src_dir)) {
        diag_plain(&ctx->diag, DIAG_ERROR, "'%s' is not a coil project (no src/ directory)", dir);
        code = EXIT_USAGE;
        goto done;
    }
    if (!fs_is_file(toml)) {
        diag_plain(&ctx->diag, DIAG_ERROR, "'%s' is not a coil project (no application.toml)", dir);
        code = EXIT_USAGE;
        goto done;
    }
    bool config_ok = config_load(toml, &ctx->arena, &ctx->diag, &proj->config);
    if (!load_profiles(ctx, proj)) config_ok = false;

    if (!fs_collect_files(src_dir, ".cl", &files, &ctx->diag)) {
        code = EXIT_USAGE;
        goto done;
    }
    if (files.len == 0) {
        diag_plain(&ctx->diag, DIAG_ERROR, "no .cl files found under '%s'", src_dir);
        code = EXIT_USAGE;
        goto done;
    }

    size_t mains = files.len;
    if (tests && fs_is_dir(test_dir)) {
        PathList more = {0};
        bool ok = fs_collect_files(test_dir, ".cl", &more, &ctx->diag);
        for (size_t i = 0; i < more.len; i++) vec_push(&files, xstrdup(more.items[i]));
        fs_free_paths(&more);
        if (!ok) {
            code = EXIT_USAGE;
            goto done;
        }
    }
    if (tests && files.len == mains) {
        diag_plain(&ctx->diag, DIAG_ERROR, "no .cl files found under '%s'", test_dir);
        code = EXIT_USAGE;
        goto done;
    }

    SemaInput *inputs = arena_alloc(&ctx->arena, files.len * sizeof *inputs);
    bool parsed = true;
    for (size_t i = 0; i < files.len; i++) {
        SourceFile *src = arena_alloc(&ctx->arena, sizeof *src);
        memset(src, 0, sizeof *src);
        CompilationUnit *unit;
        if (!parse_file(ctx, files.items[i], src, &unit)) parsed = false;
        inputs[i].unit = unit;
        inputs[i].is_test = i >= mains;
        inputs[i].rel_path = arena_strdup(&ctx->arena, files.items[i] + strlen(i >= mains ? test_dir : src_dir) + 1);
    }
    proj->file_count = files.len;
    if (!parsed || !config_ok) {
        code = finish(ctx);
        goto done;
    }
    sema_check(inputs, files.len, &ctx->arena, &ctx->diag, &proj->program);
    code = finish(ctx);

done:
    fs_free_paths(&files);
    free(src_dir);
    free(test_dir);
    free(toml);
    return code;
}

/* Is there something for `coil test`? */
static bool has_tests(Ctx *ctx, const char *dir) {
    char *test_dir = fs_join(dir, "test");
    PathList files = {0};
    bool found = fs_is_dir(test_dir) && fs_collect_files(test_dir, ".cl", &files, &ctx->diag) && files.len;
    fs_free_paths(&files);
    free(test_dir);
    return found;
}

static const char *project_name(Ctx *ctx, const Project *proj) {
    if (proj->config.name) return proj->config.name;
    char *abs = fs_realpath(proj->dir);
    const char *name = arena_strdup(&ctx->arena, abs ? fs_basename(abs) : "app");
    free(abs);
    return name[0] ? name : "app";
}

/* Directory holding include/coil/runtime.hpp: $COIL_RUNTIME, else
 * <dir of coil binary>/../runtime. */
static char *find_runtime(Ctx *ctx) {
    const char *env = getenv("COIL_RUNTIME");
    char *dir = NULL;
    if (env && env[0]) {
        dir = xstrdup(env);
    } else {
        char *exe = fs_exe_dir();
        if (exe) {
            dir = fs_join(exe, "../runtime");
            free(exe);
        }
    }
    if (dir) {
        char *hdr = fs_join(dir, "include/coil/runtime.hpp");
        bool ok = fs_is_file(hdr);
        free(hdr);
        if (ok) return dir;
    }
    diag_plain(&ctx->diag, DIAG_ERROR,
               "cannot find the Coil runtime (looked in '%s'); set COIL_RUNTIME to the runtime directory",
               dir ? dir : "<unknown>");
    free(dir);
    return NULL;
}

/* FNV-1a. */
static void hash_bytes(uint64_t *h, const void *data, size_t len) {
    const unsigned char *p = data;
    for (size_t i = 0; i < len; i++) *h = (*h ^ p[i]) * 1099511628211u;
}

static void hash_str(uint64_t *h, const char *s) { hash_bytes(h, s ? s : "", s ? strlen(s) + 1 : 1); }

/* SQLite as an object file. Compiling it takes a while, so the object is kept
 * in the user's cache directory (or in build_dir, if that can't be written),
 * under a name that changes with its source and the compiler. `self` is coil,
 * when it is the compiler, and else `cxx` is. Caller frees; NULL on failure. */
static char *sqlite_object(Ctx *ctx, const char *cxx, const char *self, const char *runtime, const char *build_dir,
                           bool quiet) {
    char *src = fs_join(runtime, "vendor/sqlite3/sqlite3.c");
    uint64_t h = 14695981039346656037u;
    FILE *f = fopen(src, "rb");
    if (!f) {
        diag_plain(&ctx->diag, DIAG_ERROR, "cannot read '%s': %s", src, strerror(errno));
        free(src);
        return NULL;
    }
    char buf[65536];
    for (size_t n; (n = fread(buf, 1, sizeof buf, f)) > 0;) hash_bytes(&h, buf, n);
    fclose(f);
    hash_str(&h, COIL_VERSION);
    hash_str(&h, self ? "bundled" : cxx);
#ifdef _WIN32
    hash_str(&h, "windows");
#else
    /* What the bundled Clang chooses between glibc and musl by. */
    hash_str(&h, getenv("COIL_LIBC"));
    hash_str(&h, fs_is_file("/usr/include/features.h") ? "headers" : "");
#endif

    char *dir = fs_cache_dir();
    if (!dir || fs_mkdirs(dir) != 0) {
        free(dir);
        dir = xstrdup(build_dir);
    }
    StrBuf name = {0}, tmp = {0};
    sb_printf(&name, "%s/sqlite3-%016" PRIx64 ".o", dir, h);
    sb_printf(&tmp, "%s.%ld.tmp", name.data, proc_id()); /* two builds may run at once */
    char *object = NULL;
    if (fs_is_file(name.data)) {
        object = xstrdup(name.data);
    } else {
        if (!quiet) diag_info("compiling SQLite (the first time only)");
        PathList args = {0};
        vec_push(&args, (char *)(self ? self : cxx));
        if (self) vec_push(&args, TOOLCHAIN_CC);
        char *const flags[] = {"-x", "c", "-O2", "-c", "-DSQLITE_OMIT_LOAD_EXTENSION", "-DSQLITE_THREADSAFE=1"};
        for (size_t i = 0; i < sizeof flags / sizeof flags[0]; i++) vec_push(&args, flags[i]);
        vec_push(&args, src);
        vec_push(&args, "-o");
        vec_push(&args, tmp.data);
        vec_push(&args, NULL);
        int status = proc_run(args.items);
        vec_free(&args);
        if (status < 0 || (status == 127 && errno == ENOENT)) {
            diag_plain(&ctx->diag, DIAG_ERROR, "cannot run C++ compiler '%s' (set CXX to choose one)", cxx);
        } else if (status != 0) {
            diag_plain(&ctx->diag, DIAG_ERROR, "compiling SQLite ('%s') failed", src);
        } else if (fs_rename(tmp.data, name.data) == 0 || fs_is_file(name.data)) {
            object = xstrdup(name.data);
        } else {
            diag_plain(&ctx->diag, DIAG_ERROR, "cannot write '%s'", name.data);
        }
        remove(tmp.data); /* gone already, unless something failed */
    }
    sb_free(&name);
    sb_free(&tmp);
    free(dir);
    free(src);
    return object;
}

typedef struct {
    bool emit_only; /* stop after writing the C++ file */
    bool quiet;     /* no progress output (coil run) */
} BuildOptions;

/* Generates C++ and compiles it. On success sets *binary (caller frees). */
static int build_project(Ctx *ctx, Project *proj, const BuildOptions *opt, char **binary) {
    *binary = NULL;
    StrBuf cpp = {0};
    const char *name = project_name(ctx, proj);
    CodegenApp app = {name, proj->config.version, proj->config.props, proj->config.prop_count, proj->profiles,
                      proj->profile_count};
    codegen_cpp(&proj->program, &app, &cpp);

    if (proj->program.has_tests) {
        StrBuf b = {0};
        sb_printf(&b, "%s-test", name);
        name = arena_strdup(&ctx->arena, b.data);
        sb_free(&b);
    }
    char *build_dir = fs_join(proj->dir, "build");
    char *gen_dir = fs_join(build_dir, "gen");
    StrBuf file = {0};
    sb_printf(&file, "%s/%s.cpp", gen_dir, name);
    StrBuf bin_name = {0};
    sb_append(&bin_name, name);
#ifdef _WIN32
    sb_append(&bin_name, ".exe");
#endif
    char *bin = fs_join(build_dir, bin_name.data);
    sb_free(&bin_name);
    char *runtime = NULL;
    char *self = NULL; /* the coil executable, when it is the compiler */
    char *sqlite = NULL; /* SQLite's object file, if the program uses a database */
    int code = EXIT_OK;

    int err = fs_mkdirs(gen_dir);
    if (!err) err = fs_write_file(file.data, cpp.data, cpp.len);
    if (err) {
        diag_plain(&ctx->diag, DIAG_ERROR, "cannot write '%s': %s", file.data, strerror(err));
        code = EXIT_USAGE;
        goto done;
    }
    if (opt->emit_only) {
        diag_info("wrote %s", file.data);
        goto done;
    }

    runtime = find_runtime(ctx);
    if (!runtime) {
        code = EXIT_USAGE;
        goto done;
    }
    PathList args = {0};
    const char *cxx = getenv("CXX");
    if (cxx && cxx[0]) {
        vec_push(&args, (char *)cxx);
    } else {
#ifdef COIL_BUNDLED_LLVM
        self = fs_exe_path();
        if (!self) {
            diag_plain(&ctx->diag, DIAG_ERROR, "cannot find the coil executable to run its C++ compiler");
            code = EXIT_USAGE;
            goto done;
        }
        cxx = self;
        vec_push(&args, self);
        vec_push(&args, TOOLCHAIN_CXX);
#else
        cxx = "g++";
        vec_push(&args, (char *)cxx);
#endif
    }

    bool data = codegen_uses_data(&proj->program, &app);
    if (data) {
        sqlite = sqlite_object(ctx, cxx, self, runtime, build_dir, opt->quiet);
        if (!sqlite) {
            vec_free(&args);
            code = EXIT_USAGE;
            goto done;
        }
    }

    StrBuf std_flag = {0}, inc_flag = {0}, sqlite_inc = {0};
    sb_printf(&std_flag, "-std=%s", proj->config.cxx_std);
    sb_printf(&inc_flag, "-I%s/include", runtime);
    sb_printf(&sqlite_inc, "%s/vendor/sqlite3", runtime);

    /* Extra flags from $COIL_CXXFLAGS, split on spaces. */
    char *extra = xstrdup(getenv("COIL_CXXFLAGS") ? getenv("COIL_CXXFLAGS") : "");
    vec_push(&args, std_flag.data);
    vec_push(&args, "-O2");
    vec_push(&args, "-pthread"); /* coil.boot's signal thread */
    vec_push(&args, inc_flag.data);
    if (data) {
        vec_push(&args, "-isystem");
        vec_push(&args, sqlite_inc.data);
    }
    for (char *tok = strtok(extra, " \t"); tok; tok = strtok(NULL, " \t")) vec_push(&args, tok);
    vec_push(&args, file.data);
    if (data) vec_push(&args, sqlite);
    vec_push(&args, "-o");
    vec_push(&args, bin);
#ifdef _WIN32
    vec_push(&args, "-lws2_32"); /* coil.web's Winsock server */
#endif
    vec_push(&args, NULL);

    if (!opt->quiet) diag_info("compiling %s", file.data);
    int status = proc_run(args.items);
    if (status < 0 || (status == 127 && errno == ENOENT)) {
        diag_plain(&ctx->diag, DIAG_ERROR, "cannot run C++ compiler '%s' (set CXX to choose one)", cxx);
        code = EXIT_USAGE;
    } else if (status != 0) {
        diag_plain(&ctx->diag, DIAG_ERROR,
                   "C++ compilation of '%s' failed; this is a bug in the coil compiler", file.data);
        code = EXIT_COMPILE_ERROR;
    } else {
        if (!opt->quiet) diag_info("built %s", bin);
        *binary = bin;
        bin = NULL;
    }
    vec_free(&args);
    free(extra);
    sb_free(&std_flag);
    sb_free(&inc_flag);
    sb_free(&sqlite_inc);

done:
    sb_free(&cpp);
    sb_free(&file);
    free(build_dir);
    free(gen_dir);
    free(bin);
    free(runtime);
    free(self);
    free(sqlite);
    return code;
}

static int cmd_init(Ctx *ctx, int argc, char **argv) {
    InitOptions opt = {NULL, false, true};
    for (int i = 0; i < argc; i++) {
        if (strcmp(argv[i], "--web") == 0) {
            opt.web = true;
        } else if (strcmp(argv[i], "--no-git") == 0 || strcmp(argv[i], "-ng") == 0) {
            opt.git = false;
        } else if (argv[i][0] == '-' || !argv[i][0] || opt.dir) {
            diag_plain(&ctx->diag, DIAG_ERROR, "init: unexpected argument '%s'", argv[i]);
            print_usage(stderr);
            return EXIT_USAGE;
        } else {
            opt.dir = argv[i];
        }
    }
    if (!opt.dir) opt.dir = ".";
    return init_project(&opt, &ctx->diag) ? EXIT_OK : EXIT_USAGE;
}

static int cmd_lsp(Ctx *ctx, int argc, char **argv) {
    for (int i = 0; i < argc; i++) {
        /* Editors add these. */
        if (strcmp(argv[i], "--stdio") != 0 && strncmp(argv[i], "--clientProcessId=", 18) != 0) {
            diag_plain(&ctx->diag, DIAG_ERROR, "lsp: unexpected argument '%s'", argv[i]);
            print_usage(stderr);
            return EXIT_USAGE;
        }
    }
    return lsp_main();
}

static int cmd_check(Ctx *ctx, int argc, char **argv) {
    if (argc > 1) {
        diag_plain(&ctx->diag, DIAG_ERROR, "check: expected at most one project directory");
        print_usage(stderr);
        return EXIT_USAGE;
    }
    Project proj;
    const char *dir = argc == 1 ? argv[0] : ".";
    int code = load_project(ctx, dir, &proj, false);
    if (code == EXIT_OK && has_tests(ctx, dir)) {
        /* src/ is right without its tests; now with them. */
        char *test_dir = fs_join(dir, "test/");
        ctx->diag.warn_under = test_dir;
        code = load_project(ctx, dir, &proj, true);
        ctx->diag.warn_under = NULL;
        free(test_dir);
    }
    if (code == EXIT_OK) {
        diag_info("checked %zu file%s (%zu class%s)", proj.file_count,
               proj.file_count == 1 ? "" : "s", proj.program.class_count,
               proj.program.class_count == 1 ? "" : "es");
    }
    return code;
}

static int cmd_build(Ctx *ctx, int argc, char **argv) {
    BuildOptions opt = {0};
    const char *dir = NULL;
    for (int i = 0; i < argc; i++) {
        if (strcmp(argv[i], "--emit-cpp") == 0) {
            opt.emit_only = true;
        } else if (argv[i][0] == '-' || dir) {
            diag_plain(&ctx->diag, DIAG_ERROR, "build: unexpected argument '%s'", argv[i]);
            print_usage(stderr);
            return EXIT_USAGE;
        } else {
            dir = argv[i];
        }
    }
    Project proj;
    int code = load_project(ctx, dir ? dir : ".", &proj, false);
    if (code != EXIT_OK) return code;
    char *bin;
    code = build_project(ctx, &proj, &opt, &bin);
    free(bin);
    if (code != EXIT_OK) finish(ctx);
    return code;
}

static int cmd_run(Ctx *ctx, int argc, char **argv) {
    const char *dir = ".";
    int i = 0;
    if (i < argc && strcmp(argv[i], "--") != 0) dir = argv[i++];
    if (i < argc && strcmp(argv[i], "--") != 0) {
        diag_plain(&ctx->diag, DIAG_ERROR, "run: put program arguments after '--'");
        print_usage(stderr);
        return EXIT_USAGE;
    }
    if (i < argc) i++; /* skip "--" */

    Project proj;
    int code = load_project(ctx, dir, &proj, false);
    if (code != EXIT_OK) return code;
    BuildOptions opt = {false, true};
    char *bin;
    code = build_project(ctx, &proj, &opt, &bin);
    if (code != EXIT_OK) {
        finish(ctx);
        return code;
    }
    Vec(char *) args = {0};
    vec_push(&args, bin);
    for (; i < argc; i++) vec_push(&args, argv[i]);
    vec_push(&args, NULL);
    proc_exec(args.items);
    diag_plain(&ctx->diag, DIAG_ERROR, "cannot run '%s': %s", bin, strerror(errno));
    vec_free(&args);
    free(bin);
    return EXIT_USAGE;
}

static int cmd_test(Ctx *ctx, int argc, char **argv) {
    const char *dir = NULL, *filter = NULL;
    BuildOptions opt = {false, true};
    for (int i = 0; i < argc; i++) {
        if (strcmp(argv[i], "--tests") == 0 && i + 1 < argc) {
            filter = argv[++i];
        } else if (strcmp(argv[i], "--emit-cpp") == 0) {
            opt.emit_only = true;
        } else if (argv[i][0] == '-' || dir) {
            diag_plain(&ctx->diag, DIAG_ERROR, "test: unexpected argument '%s'", argv[i]);
            print_usage(stderr);
            return EXIT_USAGE;
        } else {
            dir = argv[i];
        }
    }
    Project proj;
    int code = load_project(ctx, dir ? dir : ".", &proj, true);
    if (code != EXIT_OK) return code;
    char *bin;
    code = build_project(ctx, &proj, &opt, &bin);
    if (code != EXIT_OK || !bin) {
        if (code != EXIT_OK) finish(ctx);
        return code;
    }
    char *args[] = {bin, filter ? "--tests" : NULL, (char *)filter, NULL};
    proc_exec(args);
    diag_plain(&ctx->diag, DIAG_ERROR, "cannot run '%s': %s", bin, strerror(errno));
    free(bin);
    return EXIT_USAGE;
}

/* ---- The editor's queries, for work on the compiler ----------------------- */

typedef struct {
    const IdeFile *files;
    size_t count;
} IdeProject;

static void ide_message(void *ctx, DiagLevel level, const SourceFile *src, size_t offset, size_t length,
                        const char *message) {
    (void)ctx, (void)length;
    const char *word = level == DIAG_ERROR ? "error" : level == DIAG_WARNING ? "warning" : "note";
    if (src) {
        SrcLoc loc = source_loc(src, offset);
        printf("%s:%u:%u: %s: %s\n", src->path, loc.line, loc.col, word, message);
    } else {
        printf("%s: %s\n", word, message);
    }
}

/* A text on one line. */
static void put_line(const char *s) {
    for (; *s; s++) {
        if (*s == '\n') fputs("\\n", stdout);
        else if (*s == '\r') fputs("\\r", stdout);
        else putchar(*s);
    }
}

static void print_location(const IdeProject *p, size_t file, size_t offset, size_t length) {
    const IdeFile *f = &p->files[file];
    unsigned line = 1, col = 1;
    for (size_t i = 0; i < offset && i < f->len; i++) {
        col++;
        if (f->text[i] == '\n') line++, col = 1;
    }
    printf("%s:%u:%u '%.*s'\n", f->rel_path, line, col, (int)length, f->text + offset);
}

/* One query about `file` at `offset`; "check" lists the messages. With a
 * filter, completion lists what starts with it, else all but the library's
 * classes and annotations. */
static void ide_query(const IdeProject *p, const char *op, size_t file, size_t offset, const char *filter) {
    if (strcmp(op, "check") == 0 || strcmp(op, "hover") == 0 || strcmp(op, "definition") == 0) {
        Diag diag;
        diag_init(&diag, stderr);
        diag.sink = ide_message;
        IdeSnapshot *snap = ide_analyze(p->files, p->count, strcmp(op, "check") == 0 ? &diag : NULL);
        IdeHover h;
        IdeLocation loc;
        if (strcmp(op, "hover") == 0) {
            if (ide_hover(snap, file, offset, &h)) {
                printf("code: %s\n", h.code);
                if (h.note) printf("note: %s\n", h.note);
                fputs("at: ", stdout);
                print_location(p, file, h.offset, h.length);
            } else {
                puts("nothing");
            }
        } else if (strcmp(op, "definition") == 0) {
            if (ide_definition(snap, file, offset, &loc)) print_location(p, loc.file, loc.offset, loc.length);
            else puts("nothing");
        } else {
            printf("%zu errors\n", diag.errors);
        }
        ide_free(snap);
    } else if (strcmp(op, "complete") == 0) {
        static const char *const kinds[] = {"keyword",    "variable", "field",     "method",        "constructor", "class",
                                            "interface",  "enum",     "constant",  "annotation",    "package"};
        IdeCompletions *c = ide_complete(p->files, p->count, file, offset);
        printf("replace %zu\n", c->length);
        bool imports = false;
        size_t hidden = 0;
        for (size_t i = 0; i < c->count; i++) {
            const IdeItem *it = &c->items[i];
            if (filter && filter[0] ? strncmp(it->label, filter, strlen(filter)) != 0 : false) continue;
            if (filter && !filter[0] && it->type && strncmp(it->type, "coil", 4) == 0 &&
                (it->kind == IDE_CLASS || it->kind == IDE_INTERFACE || it->kind == IDE_ENUM || it->kind == IDE_ANNOTATION)) {
                hidden++;
                continue;
            }
            printf("%u %s %s", it->rank, kinds[it->kind], it->label);
            if (it->params) fputs(it->params, stdout);
            if (it->type) printf(" : %s", it->type);
            if (strcmp(it->insert, it->label) != 0) printf("  insert=%s", it->insert);
            if (it->import) {
                fputs("  import=", stdout);
                put_line(it->import);
                imports = true;
            }
            putchar('\n');
        }
        if (hidden) printf("(%zu from coil)\n", hidden);
        if (imports) print_location(p, file, c->import_offset, 0);
        ide_free_completions(c);
    } else if (strcmp(op, "signature") == 0) {
        IdeSignatures *s = ide_signatures(p->files, p->count, file, offset);
        if (!s) puts("nothing");
        for (size_t i = 0; s && i < s->count; i++) {
            const IdeSignature *sig = &s->items[i];
            printf("%c %s\n", i == s->active ? '>' : ' ', sig->label);
            if (i == s->active && s->active_param < sig->param_count) {
                const IdeParam *q = &sig->params[s->active_param];
                printf("  parameter %zu: %.*s\n", s->active_param, (int)(q->end - q->start), sig->label + q->start);
            }
        }
        ide_free_signatures(s);
    } else {
        puts("unknown query");
    }
}

/* Reads a line of a batch; false at the end. */
static bool read_line(char *buf, size_t n) {
    if (!fgets(buf, (int)n, stdin)) return false;
    buf[strcspn(buf, "\r\n")] = '\0';
    return true;
}

/* A file named by its path in src/, or "test:shop/CartTest.cl": in test/. */
static IdeFile ide_file(const char *path, const char *text, size_t len) {
    bool test = strncmp(path, "test:", 5) == 0;
    IdeFile f = {path, path + (test ? 5 : 0), text, len, test};
    return f;
}

/* `coil ide batch`: cases from stdin, each
 *   case <operation> <files> <target> <offset>
 * then per file `file <path under src/> <bytes>` and that many bytes. */
static int ide_batch(Ctx *ctx) {
    char line[1024], op[32];
    size_t done = 0;
    while (read_line(line, sizeof line)) {
        size_t count, target, offset;
        if (sscanf(line, "case %31s %zu %zu %zu", op, &count, &target, &offset) != 4 || count > 1000) {
            diag_plain(&ctx->diag, DIAG_ERROR, "ide batch: bad case '%s'", line);
            return EXIT_USAGE;
        }
        IdeFile *files = xcalloc(count + 1, sizeof *files);
        char **owned = xcalloc(2 * count + 1, sizeof *owned);
        for (size_t i = 0; i < count; i++) {
            char path[512];
            size_t len;
            if (!read_line(line, sizeof line) || sscanf(line, "file %511s %zu", path, &len) != 2 || len > (1u << 26)) {
                diag_plain(&ctx->diag, DIAG_ERROR, "ide batch: bad file line");
                return EXIT_USAGE;
            }
            owned[2 * i] = xstrdup(path);
            owned[2 * i + 1] = xcalloc(len + 1, 1);
            if (fread(owned[2 * i + 1], 1, len, stdin) != len) {
                diag_plain(&ctx->diag, DIAG_ERROR, "ide batch: short input");
                return EXIT_USAGE;
            }
            files[i] = ide_file(owned[2 * i], owned[2 * i + 1], len);
        }
        IdeProject project = {files, count};
        ide_query(&project, op, target, offset, NULL);
        printf("== done %zu\n", ++done);
        fflush(stdout);
        for (size_t i = 0; i < 2 * count; i++) free(owned[i]);
        free(owned);
        free(files);
    }
    return EXIT_OK;
}

/* A golden test: a project and queries about it in one text.
 *   == file shop/Main.cl     the file's text follows; `$$` marks where each
 *                            query's text goes
 *   == <query>[:<filter>] <text>
 * where <text> (\n: a newline) has `|` at the cursor; `@ <text>` instead looks
 * for <text> (without the `|`) in the files as they are. */
typedef struct {
    char *path;
    StrBuf text;
} TestFile;

typedef Vec(TestFile) TestFiles;

/* \n in a query's text. */
static void unescape(StrBuf *b, const char *s) {
    for (; *s; s++) {
        if (*s == '\\' && s[1] == 'n') sb_append(b, "\n"), s++;
        else sb_append_n(b, s, 1);
    }
}

static void run_case(const TestFiles *tf, const char *line, size_t at_file, size_t at_offset) {
    printf("== %s\n", line);
    char op[64];
    int used = 0;
    if (sscanf(line, "%63s %n", op, &used) != 1) return;
    char *filter = strchr(op, ':');
    if (filter) *filter++ = '\0';
    bool search = strncmp(line + used, "@ ", 2) == 0;
    StrBuf query = {0};
    unescape(&query, line + used + (search ? 2 : 0));
    const char *bar = query.data ? strchr(query.data, '|') : NULL;
    size_t before = bar ? (size_t)(bar - query.data) : query.len;
    StrBuf needle = {0};
    sb_append_n(&needle, query.data ? query.data : "", before);
    if (bar) sb_append(&needle, bar + 1);

    IdeFile *files = xcalloc(tf->len + 1, sizeof *files);
    StrBuf replaced = {0};
    size_t target = tf->len, offset = 0;
    for (size_t i = 0; i < tf->len; i++) {
        const TestFile *f = &tf->items[i];
        files[i] = ide_file(f->path, f->text.data ? f->text.data : "", f->text.len);
        const char *hit = search && target == tf->len && needle.data && f->text.data ? strstr(f->text.data, needle.data) : NULL;
        if (hit) target = i, offset = (size_t)(hit - f->text.data) + before;
        if (!search && i == at_file) {
            sb_append_n(&replaced, f->text.data, at_offset);
            sb_append(&replaced, needle.data ? needle.data : "");
            sb_append(&replaced, f->text.data + at_offset);
            files[i].text = replaced.data;
            files[i].len = replaced.len;
            target = i;
            offset = at_offset + before;
        }
    }
    if (target == tf->len && strcmp(op, "check") != 0) {
        puts("no such place");
    } else {
        IdeProject project = {files, tf->len};
        ide_query(&project, op, target, offset, filter ? filter : "");
    }
    free(files);
    sb_free(&replaced);
    sb_free(&needle);
    sb_free(&query);
}

static int ide_test(Ctx *ctx, const char *path) {
    SourceFile src;
    if (source_load(&src, &ctx->arena, path) != 0) {
        diag_plain(&ctx->diag, DIAG_ERROR, "cannot read '%s'", path);
        return EXIT_USAGE;
    }
    TestFiles tf = {0};
    size_t at_file = 0, at_offset = 0;
    bool in_file = false;
    for (unsigned n = 1; n <= src.line_count; n++) {
        StrView line = source_line(&src, n);
        if (line.len > 8 && strncmp(line.ptr, "== file ", 8) == 0) {
            TestFile f = {arena_strndup(&ctx->arena, line.ptr + 8, line.len - 8), {0}};
            vec_push(&tf, f);
            in_file = true;
        } else if (line.len > 3 && strncmp(line.ptr, "== ", 3) == 0) {
            in_file = false;
            run_case(&tf, arena_strndup(&ctx->arena, line.ptr + 3, line.len - 3), at_file, at_offset);
        } else if (in_file && tf.len && n < src.line_count) {
            StrBuf *b = &tf.items[tf.len - 1].text;
            const char *text = arena_strndup(&ctx->arena, line.ptr, line.len);
            const char *mark = strstr(text, "$$");
            if (mark) {
                at_file = tf.len - 1;
                at_offset = b->len + (size_t)(mark - text);
                sb_append_n(b, text, (size_t)(mark - text));
                sb_append(b, mark + 2);
            } else {
                sb_append(b, text);
            }
            sb_append(b, "\n");
        }
    }
    for (size_t i = 0; i < tf.len; i++) sb_free(&tf.items[i].text);
    vec_free(&tf);
    return EXIT_OK;
}

/* coil ide <hover|definition|complete|signature|check> <dir> [<file> <line>:<col>]
 * coil ide test <file>, coil ide batch */
static int cmd_ide(Ctx *ctx, int argc, char **argv) {
    if (argc == 1 && strcmp(argv[0], "batch") == 0) return ide_batch(ctx);
    if (argc == 2 && strcmp(argv[0], "test") == 0) return ide_test(ctx, argv[1]);
    bool check = argc >= 2 && strcmp(argv[0], "check") == 0;
    unsigned line = 1, col = 1;
    if (!(check && argc == 2) && (argc != 4 || sscanf(argv[3], "%u:%u", &line, &col) != 2)) {
        diag_plain(&ctx->diag, DIAG_ERROR, "ide: expected <query> <dir> <file.cl> <line>:<col>");
        return EXIT_USAGE;
    }
    char *src_dir = fs_join(argv[1], "src");
    PathList paths = {0};
    if (!fs_collect_files(src_dir, ".cl", &paths, &ctx->diag)) {
        free(src_dir);
        return EXIT_USAGE;
    }
    IdeFile *files = arena_alloc(&ctx->arena, (paths.len + 1) * sizeof *files);
    size_t target = paths.len, prefix = strlen(src_dir) + 1;
    int code = EXIT_OK;
    for (size_t i = 0; i < paths.len; i++) {
        SourceFile *src = arena_alloc(&ctx->arena, sizeof *src);
        if (source_load(src, &ctx->arena, paths.items[i]) != 0) {
            diag_plain(&ctx->diag, DIAG_ERROR, "cannot read '%s'", paths.items[i]);
            code = EXIT_USAGE;
            goto done;
        }
        const char *rel = arena_strdup(&ctx->arena, paths.items[i] + prefix);
        files[i] = ide_file(rel, src->text, src->len);
        const char *want = argc == 4 ? argv[2] : "";
        if (strncmp(want, "src/", 4) == 0) want += 4;
        if (strcmp(want, rel) == 0) target = i;
    }
    size_t offset = 0;
    if (!check) {
        if (target == paths.len) {
            diag_plain(&ctx->diag, DIAG_ERROR, "ide: no file '%s' under '%s'", argv[2], src_dir);
            code = EXIT_USAGE;
            goto done;
        }
        const IdeFile *f = &files[target];
        for (unsigned at = 1; at < line && offset < f->len; offset++) {
            if (f->text[offset] == '\n') at++;
        }
        offset += col ? col - 1 : 0;
        if (offset > f->len) offset = f->len;
    }
    IdeProject project = {files, paths.len};
    ide_query(&project, argv[0], target, offset, NULL);
done:
    fs_free_paths(&paths);
    free(src_dir);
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
    } else if (strcmp(cmd, "ide") == 0) {
        code = cmd_ide(&ctx, argc - 2, argv + 2);
    } else if (strcmp(cmd, "init") == 0) {
        code = cmd_init(&ctx, argc - 2, argv + 2);
    } else if (strcmp(cmd, "lsp") == 0) {
        code = cmd_lsp(&ctx, argc - 2, argv + 2);
    } else if (strcmp(cmd, "test") == 0) {
        code = cmd_test(&ctx, argc - 2, argv + 2);
    } else if (strcmp(cmd, "check") == 0) {
        code = cmd_check(&ctx, argc - 2, argv + 2);
    } else if (strcmp(cmd, "build") == 0) {
        code = cmd_build(&ctx, argc - 2, argv + 2);
    } else if (strcmp(cmd, "run") == 0) {
        code = cmd_run(&ctx, argc - 2, argv + 2);
    } else {
        diag_plain(&ctx.diag, DIAG_ERROR, "unknown command '%s'", cmd);
        print_usage(stderr);
        code = EXIT_USAGE;
    }

    arena_free(&ctx.arena);
    return code;
}
