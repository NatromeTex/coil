/* coil init: writes a new project. */
#include "coil/init.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "coil/common.h"
#include "coil/fs.h"
#include "coil/token.h"

/* In the templates, @P is the package and @C the application's class. */
static const char plain_app[] =
    "entry @P.@C;\n"
    "\n"
    "import coil.Logger;\n"
    "\n"
    "@Logger\n"
    "public class @C {\n"
    "\n"
    "    void main() {\n"
    "        log.info(\"Hello from Coil\");\n"
    "    }\n"
    "}\n";

static const char web_app[] =
    "entry @P.@C;\n"
    "\n"
    "import coil.boot.Application;\n"
    "import coil.boot.CoilApplication;\n"
    "import coil.util.List;\n"
    "\n"
    "@Application\n"
    "public class @C {\n"
    "\n"
    "    void main(Int argc, List<String> argv) {\n"
    "        CoilApplication.run(@C.class, argc, argv);\n"
    "    }\n"
    "}\n";

static const char web_controller[] =
    "module @P;\n"
    "\n"
    "import coil.web.RestController;\n"
    "import coil.web.httpMethod.Get;\n"
    "\n"
    "@RestController\n"
    "public class HelloController {\n"
    "\n"
    "    @Get(\"/hello\")\n"
    "    String hello() {\n"
    "        return \"Hello from Coil\";\n"
    "    }\n"
    "}\n";

typedef struct {
    StrBuf project; /* my-service */
    StrBuf package; /* myservice */
    StrBuf cls;     /* MyServiceApp */
} Names;

/* Only ASCII, whatever the locale. */
static bool is_word_char(char c) { return (unsigned char)c < 128 && isalnum((unsigned char)c); }

/* Whether `s` ends in "app", in any case. */
static bool ends_in_app(const StrBuf *s) {
    if (s->len < 3) return false;
    const char *end = s->data + s->len - 3;
    return tolower((unsigned char)end[0]) == 'a' && tolower((unsigned char)end[1]) == 'p' &&
           tolower((unsigned char)end[2]) == 'p';
}

/* The last part of the directory's path. It may not exist yet, and "." needs
 * looking up. Caller frees. */
static char *directory_name(const char *dir) {
    char *path = fs_is_dir(dir) ? fs_realpath(dir) : NULL;
    if (!path) path = xstrdup(dir);
    for (;;) {
        const char *base = fs_basename(path);
        size_t start = (size_t)(base - path);
        if (start == 0 || (base[0] && strcmp(base, ".") != 0)) {
            char *name = xstrdup(base);
            free(path);
            return name;
        }
        path[start - 1] = '\0'; /* "dir/" and "dir/." are "dir" */
    }
}

/* The project's names, from its directory's. Reports names that had to change,
 * and returns false for a keyword. Dropping punctuation and capitals for the
 * package, as in my-service, is no such change. */
static bool make_names(const char *base, Names *n, Diag *diag) {
    size_t end = strlen(base);
    while (end > 0 && !is_word_char(base[end - 1])) end--;
    bool gap = false; /* something other than a letter or digit came before */
    for (size_t i = 0; i < end; i++) {
        char c = base[i];
        if (!is_word_char(c)) {
            /* What application.toml's name can't have becomes one '-'. */
            char keep = c == '.' || c == '_' ? c : '-';
            if (n->project.len && !gap) sb_append_n(&n->project, &keep, 1);
            gap = true;
            continue;
        }
        char lower = (char)tolower((unsigned char)c), upper = (char)toupper((unsigned char)c);
        if (!n->package.len && isdigit((unsigned char)c)) {
            sb_append(&n->package, "app");
            sb_append(&n->cls, "App");
        }
        sb_append_n(&n->cls, gap || !n->cls.len ? &upper : &c, 1);
        sb_append_n(&n->package, &lower, 1);
        sb_append_n(&n->project, &c, 1);
        gap = false;
    }
    if (!n->project.len) {
        sb_append(&n->project, "app");
        sb_append(&n->package, "app");
        sb_append(&n->cls, "App");
    }
    if (!ends_in_app(&n->cls)) sb_append(&n->cls, "App");
    if (token_keyword_lookup(n->package.data, n->package.len) != TOK_IDENT) {
        diag_plain(diag, DIAG_ERROR, "'%s' can't name a project: '%s' is a keyword, and the package would be called that",
                   base, n->package.data);
        return false;
    }
    /* build/gen is where the generated C++ goes. */
    if (strcmp(n->project.data, "gen") == 0) sb_append(&n->project, "-app");
    if (strcmp(n->project.data, base) != 0) {
        diag_plain(diag, DIAG_WARNING, "'%s' can't be used as the project's name; it is called '%s'", base,
                   n->project.data);
    }
    if (strcmp(n->package.data, "coil") == 0) {
        sb_append(&n->package, "app");
        diag_plain(diag, DIAG_WARNING, "package 'coil' is reserved for the Coil library; the package is called '%s'",
                   n->package.data);
    } else if (isdigit((unsigned char)n->project.data[0])) {
        diag_plain(diag, DIAG_WARNING, "a package's name can't start with a digit; the package is called '%s'",
                   n->package.data);
    }
    return true;
}

static bool write_file(const char *path, const StrBuf *text, Diag *diag) {
    int err = fs_write_file(path, text->data, text->len);
    if (err) {
        diag_plain(diag, DIAG_ERROR, "cannot write '%s': %s", path, strerror(err));
        return false;
    }
    diag_info("created %s", path);
    return true;
}

static bool write_source(const char *dir, const char *cls, const char *template, const Names *n, Diag *diag) {
    StrBuf text = {0}, file = {0};
    for (const char *s = template; *s; s++) {
        if (s[0] == '@' && (s[1] == 'P' || s[1] == 'C') && !is_word_char(s[2])) {
            sb_append(&text, *++s == 'P' ? n->package.data : n->cls.data);
        } else {
            sb_append_n(&text, s, 1);
        }
    }
    sb_printf(&file, "%s/%s.cl", dir, cls);
    bool ok = write_file(file.data, &text, diag);
    sb_free(&text);
    sb_free(&file);
    return ok;
}

/* Whether a .gitignore has a line that covers the project's build/. */
static bool ignores_build(const char *text) {
    while (*text) {
        size_t len = strcspn(text, "\n"), n = len;
        while (n > 0 && (text[n - 1] == '\r' || text[n - 1] == ' ')) n--;
        StrView line = {text, n};
        if (sv_eq_cstr(line, "build") || sv_eq_cstr(line, "build/") || sv_eq_cstr(line, "/build") ||
            sv_eq_cstr(line, "/build/")) {
            return true;
        }
        text += len + (text[len] == '\n');
    }
    return false;
}

/* Adds build/ to .gitignore, keeping what is there. The leading '/' keeps a
 * package named "build" from being ignored, too. */
static bool write_gitignore(const char *dir, Diag *diag) {
    char *path = fs_join(dir, ".gitignore");
    StrBuf old = {0}, text = {0};
    bool ok = true;
    int err = 0;
    sb_append(&old, "");
    if (!fs_is_file(path)) {
        sb_append(&text, "/build/\n");
        ok = write_file(path, &text, diag);
        goto done;
    }
    FILE *f = fopen(path, "rb");
    if (f) {
        char buf[4096];
        for (size_t n; (n = fread(buf, 1, sizeof buf, f)) > 0;) sb_append_n(&old, buf, n);
        if (ferror(f)) err = EIO;
        fclose(f);
    } else {
        err = errno;
    }
    if (!err && !ignores_build(old.data)) {
        f = fopen(path, "ab");
        if (f) {
            if (old.len && old.data[old.len - 1] != '\n') fputs("\n", f);
            fputs("/build/\n", f);
            if (ferror(f)) err = EIO;
            if (fclose(f) != 0 && !err) err = errno ? errno : EIO;
        } else {
            err = errno;
        }
        if (!err) diag_info("added /build/ to %s", path);
    }
    if (err) {
        diag_plain(diag, DIAG_ERROR, "cannot update '%s': %s", path, strerror(err));
        ok = false;
    }
done:
    sb_free(&old);
    sb_free(&text);
    free(path);
    return ok;
}

/* Whether `dir` (absolute) or a directory above it has a .git, which is a
 * file in worktrees and submodules. */
static bool in_repository(const char *dir) {
    char *p = xstrdup(dir);
    bool found = false;
    for (;;) {
        char *git = fs_join(p, ".git");
        found = fs_is_dir(git) || fs_is_file(git);
        free(git);
        char *slash = strrchr(p, '/');
        if (found || !slash) break;
        *slash = '\0';
    }
    free(p);
    return found;
}

/* A project without a repository is still a project: problems are warnings. */
static void git_init(const char *dir, const char *abs, Diag *diag) {
    if (in_repository(abs)) {
        diag_info("skipped git init: already in a git repository");
        return;
    }
    char *args[] = {"git", "init", "-q", "--", (char *)dir, NULL};
    int status = proc_run(args);
    if (status < 0 || (status == 127 && errno == ENOENT)) {
        diag_plain(diag, DIAG_WARNING, "cannot run git, so the project has no repository (--no-git skips this)");
    } else if (status != 0) {
        diag_plain(diag, DIAG_WARNING, "git init failed, so the project has no repository");
    } else {
        diag_info("created a git repository");
    }
}

bool init_project(const InitOptions *opt, Diag *diag) {
    bool ok = false;
    Names names = {0};
    StrBuf package_dir = {0}, config = {0};
    PathList sources = {0};
    char *abs = NULL, *base = NULL;
    char *toml = fs_join(opt->dir, "application.toml");
    char *src = fs_join(opt->dir, "src");

    if (fs_is_file(toml)) {
        diag_plain(diag, DIAG_ERROR, "'%s' is a coil project already (it has an application.toml)", opt->dir);
        goto done;
    }
    if (fs_is_dir(src)) {
        if (!fs_collect_files(src, ".cl", &sources, diag)) goto done;
        if (sources.len) {
            diag_plain(diag, DIAG_ERROR, "'%s' has Coil code already ('%s')", opt->dir, sources.items[0]);
            goto done;
        }
    }
    base = directory_name(opt->dir);
    if (!make_names(base, &names, diag)) goto done;
    int err = fs_mkdirs(opt->dir);
    if (!err && !(abs = fs_realpath(opt->dir))) err = errno ? errno : EIO;
    if (err) {
        diag_plain(diag, DIAG_ERROR, "cannot create '%s': %s", opt->dir, strerror(err));
        goto done;
    }

    sb_printf(&package_dir, "%s/%s", src, names.package.data);
    err = fs_mkdirs(package_dir.data);
    if (err) {
        diag_plain(diag, DIAG_ERROR, "cannot create '%s': %s", package_dir.data, strerror(err));
        goto done;
    }
    sb_printf(&config, "name = \"%s\"\nversion = \"0.1.0\"\n", names.project.data);
    if (opt->web) sb_append(&config, "\n[server]\nport = 8080\n");

    ok = write_file(toml, &config, diag) &&
         write_source(package_dir.data, names.cls.data, opt->web ? web_app : plain_app, &names, diag) &&
         (!opt->web || write_source(package_dir.data, "HelloController", web_controller, &names, diag)) &&
         write_gitignore(opt->dir, diag);
    if (!ok) goto done;
    if (opt->git) git_init(opt->dir, abs, diag);

    const char *quote = strchr(opt->dir, ' ') ? "\"" : "";
    if (strcmp(opt->dir, ".") == 0) {
        diag_info("start it with: coil run");
    } else {
        diag_info("start it with: coil run %s%s%s", quote, opt->dir, quote);
    }

done:
    sb_free(&names.project);
    sb_free(&names.package);
    sb_free(&names.cls);
    sb_free(&package_dir);
    sb_free(&config);
    fs_free_paths(&sources);
    free(abs);
    free(base);
    free(toml);
    free(src);
    return ok;
}
