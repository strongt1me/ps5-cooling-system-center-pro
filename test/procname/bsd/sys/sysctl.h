/* sysctl() of FreeBSD as far as src/procmgr.c uses it; kill_test.c answers it. */
#pragma once
#include <stddef.h>
#define CTL_KERN       1
#define KERN_PROC      14
#define KERN_BOOTTIME  21
#define KERN_PROC_PID  1
#define KERN_PROC_PROC 8
int sysctl(const int *name, unsigned namelen, void *old, size_t *oldlen, const void *newp, size_t newlen);
