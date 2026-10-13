/* PyOS_CheckStack for OpenBL's Python 2.1 (USE_STACKCHECK in config.h).

   The interpreter recurses on the C stack: every Python call, and repr(),
   str() and comparisons of instances, go deeper. The recursion limit alone
   does not keep that within the stack (at the default of 1000, recursion
   through __repr__ overflows a 1 MB stack even in an optimised build), and
   Python 2.1's own check is for 32-bit MSVC only and cannot catch a second
   overflow. This one compares the stack pointer with the thread's stack
   bounds: once less than the margin is left, Python raises MemoryError
   ("Stack overflow") instead of crashing. ceval checks every 10 calls, so the
   margin covers 10 of the largest frames (debug builds') with room to spare. */

#if defined(__linux__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE /* pthread_getattr_np */
#endif

#include "Python.h"

#define OPENBL_STACK_MARGIN (256 * 1024)

#if defined(_WIN32)

#include <windows.h>

int
PyOS_CheckStack(void)
{
	ULONG_PTR low = 0, high = 0;
	char here;
	GetCurrentThreadStackLimits(&low, &high);
	return (ULONG_PTR)&here < low + OPENBL_STACK_MARGIN;
}

#elif defined(__linux__)

#include <pthread.h>

int
PyOS_CheckStack(void)
{
	pthread_attr_t attr;
	void *low = NULL;
	size_t size = 0;
	char here;
	if (pthread_getattr_np(pthread_self(), &attr) != 0)
		return 0;
	pthread_attr_getstack(&attr, &low, &size);
	pthread_attr_destroy(&attr);
	return low != NULL && (char *)&here < (char *)low + OPENBL_STACK_MARGIN;
}

#else

int
PyOS_CheckStack(void)
{
	return 0;
}

#endif
