#ifndef COIL_DRIVER_H
#define COIL_DRIVER_H

/* Entry point for the `coil` command line. Returns the process exit code:
 * 0 success, 1 compile errors, 2 usage or I/O errors. */
int coil_main(int argc, char **argv);

#endif
