/* PyErr_CheckSignals for OpenBL's Python 2.1 (in place of Python/sigcheck.c).

   Without HAVE_SIGNAL_H the interpreter asks this every checkinterval (10)
   instructions of a script (Python/ceval.c), and long arithmetic asks it as
   it goes (Objects/longobject.c): whether something should break the script
   off. There are no signals here; the script host may set a function that
   says so, for mods' scripts that never end (docs/MODS.md#events). */

#include "Python.h"

int (*openbl_script_check)(void) = 0;

int
PyErr_CheckSignals(void)
{
	return openbl_script_check ? openbl_script_check() : 0;
}
