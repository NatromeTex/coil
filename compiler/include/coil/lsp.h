#ifndef COIL_LSP_H
#define COIL_LSP_H

/* `coil lsp`: a Language Server Protocol server on stdin and stdout, until the
 * client says `exit` or closes stdin. Returns the process's exit code: 0 after
 * `shutdown`, else 1. */
int lsp_main(void);

#endif
