#ifndef _WIN32
#define _XOPEN_SOURCE 700
#endif

#include "coil/tag.h"

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <io.h>
#include <wchar.h>
#include <windows.h>
#else
#include <unistd.h>
#endif

#ifdef _WIN32
/* Whether f is a console, which is told to understand escape codes, or a
 * terminal such as Git Bash's: that is a pipe named "\\msys-...-pty0-to-master". */
static bool is_terminal(FILE *f) {
    HANDLE h = (HANDLE)_get_osfhandle(_fileno(f));
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD mode;
    if (GetConsoleMode(h, &mode)) return SetConsoleMode(h, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING) != 0;
    if (GetFileType(h) != FILE_TYPE_PIPE) return false;
    struct {
        FILE_NAME_INFO info;
        WCHAR rest[MAX_PATH];
    } name;
    memset(&name, 0, sizeof name);
    if (!GetFileInformationByHandleEx(h, FileNameInfo, &name, sizeof name - sizeof(WCHAR))) return false;
    const WCHAR *s = name.info.FileName;
    return (wcsstr(s, L"msys-") || wcsstr(s, L"cygwin-")) && wcsstr(s, L"-pty");
}
#else
static bool is_terminal(FILE *f) {
    const char *term = getenv("TERM");
    return isatty(fileno(f)) && !(term && strcmp(term, "dumb") == 0);
}
#endif

void print_tag(FILE *f, Tag tag) {
    static const struct {
        const char *color, *text;
    } tags[] = {{"\033[1;31m", "ERROR"}, {"\033[1;33m", "WARNING:"}, {"\033[0;36m", "INFO"}};
    const char *no_color = getenv("NO_COLOR");
    if (!(no_color && no_color[0]) && is_terminal(f)) {
        fprintf(f, "[%s%s\033[0m] ", tags[tag].color, tags[tag].text);
    } else {
        fprintf(f, "[%s] ", tags[tag].text);
    }
}
