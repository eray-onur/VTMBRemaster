/* Python 2.1 asks the platform where its installation is (PC/getpathp.c reads
   the registry and probes the disk). OpenBL's interpreter has none: modules
   come from the game's file system through the script host's import hook,
   which also sets sys.path. */

#include "Python.h"

static char empty[] = "";

char *Py_GetPath(void) { return empty; }
char *Py_GetPrefix(void) { return empty; }
char *Py_GetExecPrefix(void) { return empty; }
char *Py_GetProgramFullPath(void) { return empty; }
