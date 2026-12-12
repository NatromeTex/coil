#include "coil/driver.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "coil/codegen.h"
#include "coil/common.h"
#include "coil/config.h"
#include "coil/diag.h"
#include "coil/fs.h"
#include "coil/lexer.h"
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
          "  build [dir] [--emit-cpp]\n"
          "                        compile a project to a native binary in <dir>/build/\n"
          "                        (--emit-cpp: stop after writing build/gen/<name>.cpp)\n"
          "  run [dir] [-- args]   build a project, then run it\n"
          "  check [dir]           parse and type-check a project without building\n"
          "  lex <file.cl>...      print the tokens of each file\n"
          "  parse <file.cl>...    print the syntax tree of each file\n"
          "\n"
          "environment:\n"
#ifdef COIL_BUNDLED_LLVM
          "  CXX                   C++ compiler to use (default: the bundled Clang)\n"
#else
          "  CXX                   C++ compiler to use (default: g++)\n"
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

/* ---- Projects ------------------------------------------------------------- */

typedef struct {
    const char *dir;
    AppConfig config;
    Program program;
    size_t file_count;
} Project;

/* Loads application.toml, parses every .cl file under src/ and runs sema. Returns an exit code. */
static int load_project(Ctx *ctx, const char *dir, Project *proj) {
    memset(proj, 0, sizeof *proj);
    proj->dir = dir;
    char *src_dir = fs_join(dir, "src");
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

    if (!fs_collect_files(src_dir, ".cl", &files, &ctx->diag)) {
        code = EXIT_USAGE;
        goto done;
    }
    if (files.len == 0) {
        diag_plain(&ctx->diag, DIAG_ERROR, "no .cl files found under '%s'", src_dir);
        code = EXIT_USAGE;
        goto done;
    }

    SemaInput *inputs = arena_alloc(&ctx->arena, files.len * sizeof *inputs);
    bool parsed = true;
    size_t prefix = strlen(src_dir) + 1;
    for (size_t i = 0; i < files.len; i++) {
        SourceFile *src = arena_alloc(&ctx->arena, sizeof *src);
        memset(src, 0, sizeof *src);
        CompilationUnit *unit;
        if (!parse_file(ctx, files.items[i], src, &unit)) parsed = false;
        inputs[i].unit = unit;
        inputs[i].rel_path = arena_strdup(&ctx->arena, files.items[i] + prefix);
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
    free(toml);
    return code;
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

#ifdef COIL_BUNDLED_LLVM
/* Adds the command for the bundled Clang, which links with the bundled LLD.
 * Its headers are in <dir of coil binary>/../lib/clang. Returns false if this
 * executable's path is unknown. */
static bool bundled_compiler(Ctx *ctx, PathList *args) {
    char *exe = fs_exe_path(), *dir = fs_exe_dir();
    bool ok = exe && dir;
    if (ok) {
        vec_push(args, arena_strdup(&ctx->arena, exe));
        vec_push(args, TOOLCHAIN_CLANG);
        vec_push(args, "--driver-mode=g++");
        vec_push(args, "--no-default-config"); /* ignore clang.cfg files */
        StrBuf flag = {0};
        sb_printf(&flag, "-resource-dir=%s/../lib/clang", dir);
        vec_push(args, arena_strdup(&ctx->arena, flag.data));
        sb_free(&flag);
        vec_push(args, "-fuse-ld=lld");
        sb_printf(&flag, "--ld-path=%s", exe);
        vec_push(args, arena_strdup(&ctx->arena, flag.data));
        sb_free(&flag);
    } else {
        diag_plain(&ctx->diag, DIAG_ERROR, "cannot find the coil executable to run its C++ compiler");
    }
    free(exe);
    free(dir);
    return ok;
}
#endif

typedef struct {
    bool emit_only; /* stop after writing the C++ file */
    bool quiet;     /* no progress output (coil run) */
} BuildOptions;

/* Generates C++ and compiles it. On success sets *binary (caller frees). */
static int build_project(Ctx *ctx, Project *proj, const BuildOptions *opt, char **binary) {
    *binary = NULL;
    StrBuf cpp = {0};
    const char *name = project_name(ctx, proj);
    CodegenApp app = {name, proj->config.version, proj->config.props, proj->config.prop_count};
    codegen_cpp(&proj->program, &app, &cpp);

    char *build_dir = fs_join(proj->dir, "build");
    char *gen_dir = fs_join(build_dir, "gen");
    StrBuf file = {0};
    sb_printf(&file, "%s/%s.cpp", gen_dir, name);
    char *bin = fs_join(build_dir, name);
    char *runtime = NULL;
    int code = EXIT_OK;

    int err = fs_mkdirs(gen_dir);
    if (!err) err = fs_write_file(file.data, cpp.data, cpp.len);
    if (err) {
        diag_plain(&ctx->diag, DIAG_ERROR, "cannot write '%s': %s", file.data, strerror(err));
        code = EXIT_USAGE;
        goto done;
    }
    if (opt->emit_only) {
        printf("coil: wrote %s\n", file.data);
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
        if (!bundled_compiler(ctx, &args)) {
            vec_free(&args);
            code = EXIT_USAGE;
            goto done;
        }
        cxx = args.items[0];
#else
        cxx = "g++";
        vec_push(&args, (char *)cxx);
#endif
    }

    StrBuf std_flag = {0}, inc_flag = {0};
    sb_printf(&std_flag, "-std=%s", proj->config.cxx_std);
    sb_printf(&inc_flag, "-I%s/include", runtime);

    /* Extra flags from $COIL_CXXFLAGS, split on spaces. */
    char *extra = xstrdup(getenv("COIL_CXXFLAGS") ? getenv("COIL_CXXFLAGS") : "");
    vec_push(&args, std_flag.data);
    vec_push(&args, "-O2");
    vec_push(&args, "-pthread"); /* coil.boot's signal thread */
    vec_push(&args, inc_flag.data);
    for (char *tok = strtok(extra, " \t"); tok; tok = strtok(NULL, " \t")) vec_push(&args, tok);
    vec_push(&args, file.data);
    vec_push(&args, "-o");
    vec_push(&args, bin);
#ifdef _WIN32
    vec_push(&args, "-lws2_32"); /* coil.web's Winsock server */
#endif
    vec_push(&args, NULL);

    if (!opt->quiet) printf("coil: compiling %s\n", file.data);
    int status = proc_run(args.items);
    if (status < 0 || (status == 127 && errno == ENOENT)) {
        diag_plain(&ctx->diag, DIAG_ERROR, "cannot run C++ compiler '%s' (set CXX to choose one)", cxx);
        code = EXIT_USAGE;
    } else if (status != 0) {
        diag_plain(&ctx->diag, DIAG_ERROR,
                   "C++ compilation of '%s' failed; this is a bug in the coil compiler", file.data);
        code = EXIT_COMPILE_ERROR;
    } else {
        if (!opt->quiet) printf("coil: built %s\n", bin);
        *binary = bin;
        bin = NULL;
    }
    vec_free(&args);
    free(extra);
    sb_free(&std_flag);
    sb_free(&inc_flag);

done:
    sb_free(&cpp);
    sb_free(&file);
    free(build_dir);
    free(gen_dir);
    free(bin);
    free(runtime);
    return code;
}

static int cmd_check(Ctx *ctx, int argc, char **argv) {
    if (argc > 1) {
        diag_plain(&ctx->diag, DIAG_ERROR, "check: expected at most one project directory");
        print_usage(stderr);
        return EXIT_USAGE;
    }
    Project proj;
    int code = load_project(ctx, argc == 1 ? argv[0] : ".", &proj);
    if (code == EXIT_OK) {
        printf("coil: checked %zu file%s (%zu class%s)\n", proj.file_count,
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
    int code = load_project(ctx, dir ? dir : ".", &proj);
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
    int code = load_project(ctx, dir, &proj);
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
