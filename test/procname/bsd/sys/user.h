/* The fields of FreeBSD's struct kinfo_proc that src/procmgr.c reads, for kill_test.c. */
#pragma once
#include <sys/time.h>
#include <sys/types.h>
#ifndef PAGE_SIZE
#define PAGE_SIZE 16384
#endif
struct kinfo_proc {
  int            ki_structsize;
  pid_t          ki_pid, ki_ppid;
  long           ki_rssize;
  struct timeval ki_start;
  char           ki_stat;
  char           ki_tdname[17];
  char           ki_comm[20];
};
