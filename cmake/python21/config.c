/* The modules built into OpenBL's Python 2.1 (Python/import.c's table).

   The game's own interpreter (vampire_python21.dll, Python 2.1.2) has the
   standard Windows set. OpenBL keeps the ones scripts can use without
   reaching the operating system, among them everything the shipped scripts
   import (math, time, strop, struct, marshal) and cPickle with cStringIO,
   which the original uses for the Python state in saves. Left out: nt, signal,
   thread, msvcrt and _locale (the operating system), pcre and regex (the old
   regular expression engines, which no shipped script uses), and the media
   modules (audioop, imageop, rgbimg). */

#include "Python.h"

extern void initarray(void);
extern void initbinascii(void);
extern void initcmath(void);
extern void initerrno(void);
extern void initgc(void);
extern void initmath(void);
extern void initmd5(void);
extern void initnew(void);
extern void initoperator(void);
extern void initsha(void);
extern void initstrop(void);
extern void initstruct(void);
extern void inittime(void);
extern void initcStringIO(void);
extern void initcPickle(void);
extern void init_codecs(void);
extern void initxreadlines(void);
extern void init_weakref(void);
extern void PyMarshal_Init(void);
extern void initimp(void);

struct _inittab _PyImport_Inittab[] = {
	{"array", initarray},
	{"binascii", initbinascii},
	{"cmath", initcmath},
	{"errno", initerrno},
	{"gc", initgc},
	{"math", initmath},
	{"md5", initmd5},
	{"new", initnew},
	{"operator", initoperator},
	{"sha", initsha},
	{"strop", initstrop},
	{"struct", initstruct},
	{"time", inittime},
	{"cStringIO", initcStringIO},
	{"cPickle", initcPickle},
	{"_codecs", init_codecs},
	{"xreadlines", initxreadlines},
	{"_weakref", init_weakref},
	{"marshal", PyMarshal_Init},
	{"imp", initimp},
	/* Listed for sys.builtin_module_names. */
	{"__main__", NULL},
	{"__builtin__", NULL},
	{"sys", NULL},
	{"exceptions", NULL},
	{0, 0}
};
