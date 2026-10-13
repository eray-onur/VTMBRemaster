/* Forced into Modules/timemodule.c under MSVC: the Universal CRT keeps only the
   underscored names of the C library's time zone globals. <sys/timeb.h> comes
   first because its struct has a field named timezone. */

#include <sys/timeb.h>
#include <time.h>

#define timezone _timezone
#define daylight _daylight
#define tzname _tzname
