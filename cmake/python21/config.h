/* OpenBL's configuration for CPython 2.1.3, embedded as a static library.

   Python 2.1 reads this as "config.h" (the file configure generates, or
   PC/config.h on Windows). It is written by hand for the two targets OpenBL
   builds: 64-bit Windows with MSVC, and 64-bit Linux with GCC or Clang
   (untested). What is left out on purpose: threads (scripts run on the
   simulation thread only), dynamic loading of extension modules, and the
   modules that reach the operating system (nt/posix, signal). */

#ifndef Py_CONFIG_H
#define Py_CONFIG_H

#define STDC_HEADERS 1
#define HAVE_PROTOTYPES 1
#define HAVE_STDARG_PROTOTYPES 1
#define HAVE_LIMITS_H 1
#define HAVE_STDDEF_H 1
#define HAVE_STDLIB_H 1
#define HAVE_STDARG_H 1
#define HAVE_FCNTL_H 1
/* Not for ceval.c (Python21.cmake): without it the interpreter calls
   PyErr_CheckSignals (sigcheck.c beside this file) every few instructions, by
   which a script can be stopped. */
#ifndef OPENBL_CHECKED_SCRIPTS
#define HAVE_SIGNAL_H 1
#endif
#define HAVE_LONG_LONG 1
#define HAVE_HYPOT 1
#define HAVE_CLOCK 1
#define HAVE_STRFTIME 1
#define HAVE_STRERROR 1
#define HAVE_MKTIME 1
#define HAVE_SETVBUF 1
#define HAVE_GETPID 1
#define RETSIGTYPE void
#define WITH_CYCLE_GC 1

/* Stack checking with OpenBL's PyOS_CheckStack (stackcheck.c); Python's own
   32-bit MSVC version in pythonrun.c is renamed out of the way when it is
   compiled (cmake/Python21.cmake). */
#define USE_STACKCHECK

#define SIZEOF_INT 4
#define SIZEOF_LONG_LONG 8
#define SIZEOF_VOID_P 8
#define SIZEOF_TIME_T 8
#define SIZEOF_FPOS_T 8

#define PREFIX ""
#define EXEC_PREFIX ""
#define PYTHONPATH ""

#if defined(_WIN32)

/* Windows keeps long at 32 bits on x64, as in the 32-bit original: ints,
   their overflow and string hashes (dictionary order) match the game's. */
#include <io.h>
#include <stdio.h>
#define MS_WIN64
#define MS_WIN32
#define MS_WINDOWS
#define NT
#define MS_NO_COREDLL
#define PLATFORM "win32"
#define SIZEOF_LONG 4
#define LONG_BIT 32
#define WORD_BIT 32
#define SIZEOF_OFF_T 4
#define LONG_LONG __int64
#define HAVE_LARGEFILE_SUPPORT
#define HAVE_SYS_UTIME_H
#define HAVE_FTIME
#define HAVE_TZNAME
#define HAVE_PUTENV
#define DONT_HAVE_SIG_ALARM
#define DONT_HAVE_SIG_PAUSE
#define BAD_STATIC_FORWARD 1
typedef int pid_t;
#ifdef _MSC_VER
#define COMPILER "[MSC 64 bit (AMD64)]"
#endif

#else /* Linux and other POSIX systems, LP64 */

#define PLATFORM "linux2"
#define SIZEOF_LONG 8
#define LONG_BIT 64
#define WORD_BIT 32
#define SIZEOF_OFF_T 8
#define LONG_LONG long long
#define HAVE_UNISTD_H 1
#define HAVE_DIRENT_H 1
#define HAVE_SYS_TIME_H 1
#define HAVE_SYS_SELECT_H 1
#define HAVE_SYS_TIMES_H 1
#define HAVE_SYS_PARAM_H 1
#define HAVE_UTIME_H 1
#define TIME_WITH_SYS_TIME 1
#define HAVE_GETTIMEOFDAY 1
#define HAVE_SELECT 1
#define HAVE_TM_ZONE 1
#define HAVE_STRUCT_TM_TM_ZONE 1
#define HAVE_FSEEKO 1
#define HAVE_FTELLO 1
#define HAVE_STRDUP 1

#endif

#endif /* !Py_CONFIG_H */
