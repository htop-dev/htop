/*
htop - LinuxProcessTable.c
(C) 2014 Hisham H. Muhammad
(C) 2020-2026 htop dev team
Released under the GNU GPLv2+, see the COPYING file
in the source distribution for its full text.
*/

#include "config.h" // IWYU pragma: keep

#include "linux/LinuxProcessTable.h"

#include <assert.h>
#include <ctype.h>
#include <dirent.h>
#include <fcntl.h>
#include <inttypes.h>
#include <limits.h>
#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <syscall.h>
#include <unistd.h>
#include <linux/capability.h> // raw syscall, no libcap  // IWYU pragma: keep // IWYU pragma: no_include <sys/capability.h>
#include <sys/stat.h>

#include "GPUMeter.h"
#include "Hashtable.h"
#include "Machine.h"
#include "Macros.h"
#include "Object.h"
#include "Process.h"
#include "Row.h"
#include "RowField.h"
#include "Scheduling.h"
#include "Settings.h"
#include "Table.h"
#include "UsersTable.h"
#include "linux/CGroupUtils.h"
#include "linux/Compat.h"
#include "linux/GPU.h"
#include "linux/LinuxMachine.h"
#include "linux/LinuxProcess.h"
#include "linux/NetLinkNet.h"
#include "linux/NetMonitor.h"
#include "linux/Platform.h" // needed for GNU/hurd to get PATH_MAX  // IWYU pragma: keep
#include "linux/ProcMonitor.h"

#ifdef HAVE_DELAYACCT
#include "linux/LibNl.h"
#endif

#if defined(MAJOR_IN_MKDEV)
#include <sys/mkdev.h>
#elif defined(MAJOR_IN_SYSMACROS)
#include <sys/sysmacros.h>
#endif

/* Not exposed yet. Defined at include/linux/sched.h */
#ifndef PF_KTHREAD
#define PF_KTHREAD 0x00200000
#endif

/* Maximum buffer size for reading COMMAND / comm */
#define MAX_CMDLINE_BUFFER_SIZE (2 * 1024 * 1024 + 512)

/* Per-syscall byte budget for the rchar/wchar network guesstimate, mirroring
 * the per-probe-clamp the eBPF path applies. */
#define NET_GUESSTIMATE_MAX_BYTES (1 << 20)

/* Inode number of the PID namespace of htop */
static ino_t rootPidNs = (ino_t)-1;


static FILE* fopenat(openat_arg_t openatArg, const char* pathname, const char* mode) {
   assert(String_eq(mode, "r")); /* only currently supported mode */

   int fd = Compat_openat(openatArg, pathname, O_RDONLY);
   if (fd < 0)
      return NULL;

   FILE* fp = fdopen(fd, mode);
   if (!fp)
      close(fd);

   return fp;
}

static pid_t strtopid(const char* str) {
   char* endptr;
   unsigned long parsedPid = strtoul(str, &endptr, 10);
   if (parsedPid == 0 || parsedPid >= INT_MAX || *endptr != '\0')
      return 0; // indicate failure by an invalid pid
   return (pid_t)parsedPid;
}

static inline uint64_t fast_strtoull_dec(char** str, size_t maxlen) {
   uint64_t result = 0;

   if (!maxlen)
      maxlen = 20; // length of maximum value of 18446744073709551615

   while (maxlen-- && **str >= '0' && **str <= '9') {
      result *= 10;
      result += **str - '0';
      (*str)++;
   }

   return result;
}

static long long fast_strtoll_dec(char** str, size_t maxlen) {
   bool neg = false;

   if (**str == '-') {
      neg = true;
      (*str)++;
   }

   unsigned long long res = fast_strtoull_dec(str, maxlen);
   assert(res <= LLONG_MAX);
   long long result = (long long)res;

   return neg ? -result : result;
}

static int fast_strtoi_dec(char** str, size_t maxlen) {
   if (!maxlen)
      maxlen = 10; // length of maximum value of 2147483647
   long long result = fast_strtoll_dec(str, maxlen);
   assert(result <= INT_MAX);
   assert(result >= INT_MIN);
   return (int)result;
}

static long fast_strtol_dec(char** str, size_t maxlen) {
   long long result = fast_strtoll_dec(str, maxlen);
   assert(result <= LONG_MAX);
   assert(result >= LONG_MIN);
   return (long)result;
}

static unsigned long fast_strtoul_dec(char** str, size_t maxlen) {
   unsigned long long result = fast_strtoull_dec(str, maxlen);
   assert(result <= ULONG_MAX);
   return (unsigned long)result;
}

static inline uint64_t fast_strtoull_hex(char** str, size_t maxlen) {
   register uint64_t result = 0;
   register int nibble, letter;
   const long valid_mask = 0x03FF007E;

   if (!maxlen)
      maxlen = 18; // length of maximum value of 0xffffffffffffffff

   while (maxlen--) {
      nibble = (unsigned char)**str;
      if (!(valid_mask & (1 << (nibble & 0x1F))))
         break;
      if ((nibble < '0') || (nibble & ~0x20) > 'F')
         break;
      letter = (nibble & 0x40) ? 'A' - '9' - 1 : 0;
      nibble &=~0x20; // to upper
      nibble ^= 0x10; // switch letters and digits
      nibble -= letter;
      nibble &= 0x0f;
      result <<= 4;
      result += (uint64_t)nibble;
      (*str)++;
   }

   return result;
}

static int sortTtyDrivers(const void* va, const void* vb) {
   const TtyDriver* a = (const TtyDriver*) va;
   const TtyDriver* b = (const TtyDriver*) vb;

   int r = SPACESHIP_NUMBER(a->major, b->major);
   if (r)
      return r;

   return SPACESHIP_NUMBER(a->minorFrom, b->minorFrom);
}

static void LinuxProcessTable_initTtyDrivers(LinuxProcessTable* this) {
   TtyDriver* ttyDrivers;

   char buf[16384];
   ssize_t r = Compat_readfile(PROCTTYDRIVERSFILE, buf, sizeof(buf));
   if (r < 0)
      return;

   size_t numDrivers = 0;
   size_t allocd = 10;
   ttyDrivers = xMallocArray(allocd, sizeof(TtyDriver));
   char* at = buf;
   char* path = NULL;
   while (at && *at != '\0') {
      /*
       * Format:
       * [name]  [node path]  [major]  [minor range]  [type]
       * serial  /dev/ttyS    4        64-95          serial
       */

      at = strchr(at, ' ');    // skip first token
      if (!at)
         goto finish;          // bail out on truncation
      while (*at == ' ') at++; // skip spaces

      const char* token = at;  // mark beginning of path
      at = strchr(at, ' ');    // find end of path
      if (!at)
         goto finish;          // bail out on truncation
      *at = '\0'; at++;        // clear and skip
      path = xStrdup(token);   // save
      while (*at == ' ') at++; // skip spaces

      token = at;              // mark beginning of major
      at = strchr(at, ' ');    // find end of major
      if (!at)
         goto finish;          // bail out on truncation
      *at = '\0'; at++;        // clear and skip
      ttyDrivers[numDrivers].major = atoi(token); // save
      while (*at == ' ') at++; // skip spaces

      token = at;              // mark beginning of minorFrom
      while (*at >= '0' && *at <= '9') at++; //find end of minorFrom
      if (*at == '-') {        // if has range
         *at = '\0'; at++;        // clear and skip
         ttyDrivers[numDrivers].minorFrom = atoi(token); // save
         token = at;              // mark beginning of minorTo
         at = strchr(at, ' ');    // find end of minorTo
         if (!at)
            goto finish;          // bail out on truncation
         *at = '\0'; at++;        // clear and skip
         ttyDrivers[numDrivers].minorTo = atoi(token); // save
      } else {                 // no range
         *at = '\0'; at++;        // clear and skip
         ttyDrivers[numDrivers].minorFrom = atoi(token); // save
         ttyDrivers[numDrivers].minorTo = atoi(token); // save
      }

      at = strchr(at, '\n');   // go to end of line
      if (at)
         at++;                 // skip
      ttyDrivers[numDrivers].path = path;
      path = NULL;
      numDrivers++;
      if (numDrivers == allocd) {
         allocd += 10;
         ttyDrivers = xReallocArray(ttyDrivers, allocd, sizeof(TtyDriver));
      }
   }
finish:
   free(path);

   ttyDrivers = xRealloc(ttyDrivers, sizeof(TtyDriver) * (numDrivers + 1));
   ttyDrivers[numDrivers].path = NULL;
   qsort(ttyDrivers, numDrivers, sizeof(TtyDriver), sortTtyDrivers);
   this->ttyDrivers = ttyDrivers;
}

ProcessTable* ProcessTable_new(Machine* host, Hashtable* pidMatchList) {
   LinuxProcessTable* this = xCalloc(1, sizeof(LinuxProcessTable));
   Object_setClass(this, Class(ProcessTable));

   ProcessTable* super = &this->super;
   ProcessTable_init(super, Class(LinuxProcess), host, pidMatchList);

   LinuxProcessTable_initTtyDrivers(this);

   // Test /proc/PID/smaps_rollup availability (faster to parse, Linux 4.14+)
   this->haveSmapsRollup = (access(PROCDIR "/self/smaps_rollup", R_OK) == 0);

   // Read PID namespace inode number
   {
      struct stat sb;
      int r = stat(PROCDIR "/self/ns/pid", &sb);
      if (r == 0) {
         rootPidNs = sb.st_ino;
      } else {
         rootPidNs = (ino_t)-1;
      }
   }

   return super;
}

void ProcessTable_delete(Object* cast) {
   LinuxProcessTable* this = (LinuxProcessTable*) cast;
   ProcessTable_done(&this->super);
   if (this->ttyDrivers) {
      for (int i = 0; this->ttyDrivers[i].path; i++) {
         free(this->ttyDrivers[i].path);
      }
      free(this->ttyDrivers);
   }
   #ifdef HAVE_DELAYACCT
   LibNl_destroyNetlinkSocket(this);
   #endif
   free(this);
}

static inline unsigned long long LinuxProcessTable_adjustTime(const LinuxMachine* lhost, unsigned long long t) {
   return t * 100 / lhost->jiffies;
}

/* Taken from: https://github.com/torvalds/linux/blob/64570fbc14f8d7cb3fe3995f20e26bc25ce4b2cc/fs/proc/array.c#L120 */
static inline ProcessState LinuxProcessTable_getProcessState(char state) {
   switch (state) {
      case 'S': return SLEEPING;
      case 'X': return DEFUNCT;
      case 'Z': return ZOMBIE;
      case 't': return TRACED;
      case 'T': return STOPPED;
      case 'D': return UNINTERRUPTIBLE_WAIT;
      case 'R': return RUNNING;
      case 'P': return BLOCKED;
      case 'I': return IDLE;
      default: return UNKNOWN;
   }
}

/*
 * Read /proc/<pid>/stat (thread-specific data)
 */
static bool LinuxProcessTable_readStatFile(LinuxProcess* lp, openat_arg_t procFd, const LinuxMachine* lhost, bool scanMainThread, char* command, size_t commLen) {
   Process* process = &lp->super;

   char buf[MAX_READ + 1];
   char path[22] = "stat";
   if (scanMainThread) {
      xSnprintf(path, sizeof(path), "task/%"PRIi32"/stat", (int32_t)Process_getPid(process));
   }
   ssize_t r = Compat_readfileat(procFd, path, buf, sizeof(buf));
   if (r < 0)
      return false;

   /* (1) pid   -  %d */
   assert(Process_getPid(process) == atoi(buf));
   char* location = strchr(buf, ' ');
   if (!location)
      return false;

   /* (2) comm  -  (%s) */
   if (!location[0] || !location[1])
      return false;

   location += 2;
   char* end = strrchr(location, ')');
   if (!end)
      return false;

   if (end < location)
      return false;

   String_safeStrncpy(command, location, MINIMUM((size_t)(end - location + 1), commLen));

   if (!end[0] || !end[1])
      return false;

   location = end + 2;

   /* (3) state  -  %c */
   process->state = LinuxProcessTable_getProcessState(location[0]);

   if (!location[0] || !location[1])
      return false;

   location += 2;

   /* (4) ppid  -  %d */
   Process_setParent(process, fast_strtoi_dec(&location, 0));

   if (!location[0])
      return false;

   location += 1;

   /* (5) pgrp  -  %d */
   process->pgrp = fast_strtoi_dec(&location, 0);

   if (!location[0])
      return false;

   location += 1;

   /* (6) session  -  %d */
   process->session = fast_strtoi_dec(&location, 0);

   if (!location[0])
      return false;

   location += 1;

   /* (7) tty_nr  -  %d */
   process->tty_nr = fast_strtoul_dec(&location, 0);

   if (!location[0])
      return false;

   location += 1;

   /* (8) tpgid  -  %d */
   process->tpgid = fast_strtoi_dec(&location, 0);

   if (!location[0])
      return false;

   location += 1;

   /* (9) flags  -  %u */
   lp->flags = fast_strtoul_dec(&location, 0);

   if (!location[0])
      return false;

   location += 1;

   /* (10) minflt  -  %lu */
   process->minflt = fast_strtoull_dec(&location, 0);

   if (!location[0])
      return false;

   location += 1;

   /* (11) cminflt  -  %lu */
   lp->cminflt = fast_strtoull_dec(&location, 0);

   if (!location[0])
      return false;

   location += 1;

   /* (12) majflt  -  %lu */
   process->majflt = fast_strtoull_dec(&location, 0);

   if (!location[0])
      return false;

   location += 1;

   /* (13) cmajflt  -  %lu */
   lp->cmajflt = fast_strtoull_dec(&location, 0);

   if (!location[0])
      return false;

   location += 1;

   /* (14) utime  -  %lu */
   lp->utime = LinuxProcessTable_adjustTime(lhost, fast_strtoull_dec(&location, 0));

   if (!location[0])
      return false;

   location += 1;

   /* (15) stime  -  %lu */
   lp->stime = LinuxProcessTable_adjustTime(lhost, fast_strtoull_dec(&location, 0));

   if (!location[0])
      return false;

   location += 1;

   /* (16) cutime  -  %ld */
   lp->cutime = LinuxProcessTable_adjustTime(lhost, fast_strtoull_dec(&location, 0));

   if (!location[0])
      return false;

   location += 1;

   /* (17) cstime  -  %ld */
   lp->cstime = LinuxProcessTable_adjustTime(lhost, fast_strtoull_dec(&location, 0));

   if (!location[0])
      return false;

   location += 1;

   /* (18) priority  -  %ld */
   process->priority = fast_strtol_dec(&location, 0);

   if (!location[0])
      return false;

   location += 1;

   /* (19) nice  -  %ld */
   process->nice = fast_strtoi_dec(&location, 0);

   if (!location[0])
      return false;

   location += 1;

   /* (20) num_threads  -  %ld */
   process->nlwp = fast_strtol_dec(&location, 0);

   if (!location[0])
      return false;

   location += 1;

   /* Skip (21) itrealvalue  -  %ld */
   location = strchr(location, ' ');

   if (!location)
      return false;

   location += 1;

   /* (22) starttime  -  %llu */
   if (process->starttime_ctime == 0) {
      process->starttime_ctime = lhost->boottime + LinuxProcessTable_adjustTime(lhost, fast_strtoll_dec(&location, 0)) / 100;
   } else {
      location = strchr(location, ' ');
      if (!location)
         return false;
   }
   location += 1;

   /* Skip (23) - (38) */
   for (int i = 0; i < 16; i++) {
      location = strchr(location, ' ');

      if (!location)
         return false;

      location += 1;
   }

   assert(location != NULL);

   /* (39) processor  -  %d */
   process->processor = fast_strtoi_dec(&location, 0);

   /* Ignore further fields */

   process->time = lp->utime + lp->stime;

   return true;
}

/*
 * Read /proc/<pid>/status (thread-specific data)
 */
static bool LinuxProcessTable_readStatusFile(Process* process, openat_arg_t procFd) {
   LinuxProcess* lp = (LinuxProcess*) process;

   unsigned long ctxt = 0;
   process->isRunningInContainer = TRI_OFF;
   process->tracer_pid = -1;

   FILE* statusfile = fopenat(procFd, "status", "r");
   if (!statusfile)
      return false;

   char buffer[PROC_LINE_LENGTH + 1] = {0};

   while (fgets(buffer, sizeof(buffer), statusfile)) {

      if (String_startsWith(buffer, "NSpid:")) {
         const char* ptr = buffer;
         int pid_ns_count = 0;
         while (*ptr && *ptr != '\n' && !isdigit((unsigned char)*ptr))
            ++ptr;

         while (*ptr && *ptr != '\n') {
            if (isdigit((unsigned char)*ptr))
               pid_ns_count++;
            while (isdigit((unsigned char)*ptr))
               ++ptr;
            while (*ptr && *ptr != '\n' && !isdigit((unsigned char)*ptr))
               ++ptr;
         }

         if (pid_ns_count > 1)
            process->isRunningInContainer = TRI_ON;

      } else if (String_startsWith(buffer, "TracerPid:")) {
         long tracerPid;
         int ok = sscanf(buffer, "TracerPid:\t%ld", &tracerPid);
         if (ok == 1 && tracerPid >= 0 && tracerPid <= INT_MAX)
            process->tracer_pid = (pid_t)tracerPid;

      } else if (String_startsWith(buffer, "voluntary_ctxt_switches:")) {
         unsigned long vctxt;
         int ok = sscanf(buffer, "voluntary_ctxt_switches:\t%lu", &vctxt);
         if (ok == 1) {
            ctxt += vctxt;
         }

      } else if (String_startsWith(buffer, "nonvoluntary_ctxt_switches:")) {
         unsigned long nvctxt;
         int ok = sscanf(buffer, "nonvoluntary_ctxt_switches:\t%lu", &nvctxt);
         if (ok == 1) {
            ctxt += nvctxt;
         }
      }
   }

   fclose(statusfile);

   lp->ctxt_diff = (ctxt > lp->ctxt_total) ? (ctxt - lp->ctxt_total) : 0;
   lp->ctxt_total = ctxt;

   return true;
}

/*
 * Classify whether a task runs in a child PID namespace from its /proc
 * entry: first by the PID namespace inode, then by the NSpid line in the
 * status file while the namespace is still undecided. A task without a
 * usable /proc entry stays undecided. Event-created rows prefer the
 * namespace inode carried by the event and only fall back to this.
 *
 * The status file is also read when the context switch counters are wanted,
 * even if the namespace is already known. Returns false if a requested
 * status file read fails.
 */
static bool LinuxProcessTable_classifyContainer(Process* process, openat_arg_t procFd, bool wantCtxt, bool wantContainer) {
   if (process->isRunningInContainer == TRI_INITIAL && rootPidNs != (ino_t)-1) {
      struct stat sb;
#if defined(HAVE_OPENAT) && defined(HAVE_FSTATAT)
      int res = fstatat(procFd, "ns/pid", &sb, 0);
#else
      char path[PATH_MAX];
      xSnprintf(path, sizeof(path), "%s/ns/pid", procFd);
      int res = stat(path, &sb);
#endif
      if (res == 0)
         process->isRunningInContainer = (sb.st_ino != rootPidNs) ? TRI_ON : TRI_OFF;
   }

   if (wantCtxt || (wantContainer && process->isRunningInContainer == TRI_INITIAL)) {
      process->isRunningInContainer = TRI_OFF;
      return LinuxProcessTable_readStatusFile(process, procFd);
   }

   return true;
}

/*
 * Classify a task created from an event. Prefer the PID namespace inode the
 * event carries, which stays valid after the task has been reaped; fall back
 * to its /proc entry when the event did not provide one.
 */
static void LinuxProcessTable_classifyContainerFromEvent(Process* proc, pid_t id, uint32_t pidNsInum) {
   proc->isRunningInContainer = TRI_INITIAL;

   if (pidNsInum != 0 && rootPidNs != (ino_t)-1) {
      proc->isRunningInContainer = ((ino_t) pidNsInum != rootPidNs) ? TRI_ON : TRI_OFF;
      return;
   }

   char path[PATH_MAX];
   xSnprintf(path, sizeof(path), PROCDIR "/%d", (int) id);

#ifdef HAVE_OPENAT
   int procFd = open(path, O_RDONLY | O_DIRECTORY | O_NOFOLLOW);
   if (procFd < 0)
      return;
#else
   openat_arg_t procFd = path;
#endif

   LinuxProcessTable_classifyContainer(proc, procFd, false, true);

#ifdef HAVE_OPENAT
   close(procFd);
#endif
}

/*
 * Gather user of task (process-shared data)
 */
static bool LinuxProcessTable_updateUser(const Machine* host, Process* process, openat_arg_t procFd, const LinuxProcess* mainTask) {
   if (mainTask) {
      process->st_uid = mainTask->super.st_uid;
      process->user = mainTask->super.user;
      return true;
   }

   struct stat sb;
#ifdef HAVE_OPENAT
   int statok = fstat(procFd, &sb);
#else
   int statok = stat(procFd, &sb);
#endif
   if (statok == -1)
      return false;

   if (process->st_uid != sb.st_uid) {
      process->st_uid = sb.st_uid;
      process->user = UsersTable_getRef(host->usersTable, sb.st_uid);
   }

   return true;
}

/*
 * Read /proc/<pid>/io (thread-specific data)
 */
/* The network rate estimate decays with a time constant, so a finished burst
 * falls below displayable resolution within a few UI updates instead of trailing off.
 * Once the smoothed rate drops below NET_RATE_ZERO_FLOOR_BPS while the counters
 * are idle, it is snapped to zero so that sub-byte echoes do not linger on screen. */
#define NET_RATE_ZERO_FLOOR_BPS 0.5

static void NetRateWindow_update(NetRateWindow* w, unsigned long long now, unsigned long long curRx, unsigned long long curTx, unsigned long long decayMs);

/* Every network tier (eBPF, netlink sock_diag, rchar/wchar estimate) passes
 * its cumulative counters through the same exponential moving average and
 * the same time source, so the rates they produce are directly comparable
 * in magnitude. */
static void LinuxProcess_updateNetRateWindow(NetRateWindow* window, const Machine* host, unsigned long long rx, unsigned long long tx) {
   /* --delay is configured in tenths of seconds; the smoothing decays with a
    * time constant of one update interval regardless of the scan rate. */
   const unsigned long long delayMs = (unsigned long long) host->settings->delay * 100;
   NetRateWindow_update(window, host->realtimeMs, rx, tx, delayMs);
}

static void LinuxProcessTable_readIoFile(LinuxProcess* lp, openat_arg_t procFd, bool scanMainThread) {
   Process* process = &lp->super;
   const Machine* host = process->super.host;
   char path[20] = "io";
   char buffer[1024];
   if (scanMainThread) {
      xSnprintf(path, sizeof(path), "task/%"PRIi32"/io", (int32_t)Process_getPid(process));
   }
   ssize_t r = Compat_readfileat(procFd, path, buffer, sizeof(buffer));
   if (r < 0) {
      lp->io_rate_read_bps = NAN;
      lp->io_rate_write_bps = NAN;
      lp->net_rate_rx_bps = NAN;
      lp->net_rate_tx_bps = NAN;
      lp->io_rchar = ULLONG_MAX;
      lp->io_wchar = ULLONG_MAX;
      lp->io_syscr = ULLONG_MAX;
      lp->io_syscw = ULLONG_MAX;
      lp->io_read_bytes = ULLONG_MAX;
      lp->io_write_bytes = ULLONG_MAX;
      lp->io_cancelled_write_bytes = ULLONG_MAX;
      lp->io_last_scan_time_ms = host->realtimeMs;
      return;
   }

   unsigned long long last_read = lp->io_read_bytes;
   unsigned long long last_write = lp->io_write_bytes;
   unsigned long long time_delta = saturatingSub(host->realtimeMs, lp->io_last_scan_time_ms);

   // Note: Linux Kernel documentation states that /proc/<pid>/io may be racy
   // on 32-bit machines. (Documentation/filesystems/proc.rst)

   char* buf = buffer;
   const char* line;
   while ((line = strsep(&buf, "\n")) != NULL) {
      switch (line[0]) {
         case 'r':
            if (line[1] == 'c' && String_startsWith(line + 2, "har: ")) {
               lp->io_rchar = strtoull(line + 7, NULL, 10);
            } else if (String_startsWith(line + 1, "ead_bytes: ")) {
               lp->io_read_bytes = strtoull(line + 12, NULL, 10);
               lp->io_rate_read_bps = time_delta ? saturatingSub(lp->io_read_bytes, last_read) * /*ms to s*/1000. / time_delta : NAN;
            }
            break;
         case 'w':
            if (line[1] == 'c' && String_startsWith(line + 2, "har: ")) {
               lp->io_wchar = strtoull(line + 7, NULL, 10);
            } else if (String_startsWith(line + 1, "rite_bytes: ")) {
               lp->io_write_bytes = strtoull(line + 13, NULL, 10);
               lp->io_rate_write_bps = time_delta ? saturatingSub(lp->io_write_bytes, last_write) * /*ms to s*/1000. / time_delta : NAN;
            }
            break;
         case 's':
            if (line[4] == 'r' && String_startsWith(line + 1, "yscr: ")) {
               lp->io_syscr = strtoull(line + 7, NULL, 10);
            } else if (String_startsWith(line + 1, "yscw: ")) {
               lp->io_syscw = strtoull(line + 7, NULL, 10);
            }
            break;
         case 'c':
            if (String_startsWith(line + 1, "ancelled_write_bytes: ")) {
               lp->io_cancelled_write_bytes = strtoull(line + 23, NULL, 10);
            }
      }
   }

   /* The rchar/wchar guesstimate counts all read(2)/write(2) activity, not
    * just network bytes. Subtract the storage-layer bytes (those really
    * fetched from / sent to disk) so file I/O does not inflate the estimate,
    * then bound the remainder by the syscall count, mirroring the eBPF probe
    * clamp: a single syscall cannot account for more than the per-call
    * budget, so an absurd byte total cannot inflate the displayed rate. */
   const unsigned long long last_syscr = lp->io_last_scan_syscr;
   const unsigned long long last_syscw = lp->io_last_scan_syscw;
   if (time_delta) {
      const unsigned long long rcharBound = saturatingSub(lp->io_syscr, last_syscr) * NET_GUESSTIMATE_MAX_BYTES;
      const unsigned long long wcharBound = saturatingSub(lp->io_syscw, last_syscw) * NET_GUESSTIMATE_MAX_BYTES;
      /* Cumulative non-storage I/O. Saturating subtraction keeps readahead
       * (counted in read_bytes before the corresponding rchar) from turning
       * the estimate negative. */
      const unsigned long long estRx = saturatingSub(lp->io_rchar, lp->io_read_bytes);
      const unsigned long long estTx = saturatingSub(lp->io_wchar, lp->io_write_bytes);
      LinuxProcess_updateNetRateWindow(&lp->netEst, host, estRx, estTx);
      lp->net_rate_rx_bps = MINIMUM(lp->netEst.rx_bps, rcharBound * /*ms to s*/1000. / time_delta);
      lp->net_rate_tx_bps = MINIMUM(lp->netEst.tx_bps, wcharBound * /*ms to s*/1000. / time_delta);
   } else {
      lp->net_rate_rx_bps = NAN;
      lp->net_rate_tx_bps = NAN;
   }

   lp->io_last_scan_syscr = lp->io_syscr;
   lp->io_last_scan_syscw = lp->io_syscw;
   lp->io_last_scan_time_ms = host->realtimeMs;
}

static void NetRateWindow_update(NetRateWindow* w, unsigned long long now, unsigned long long curRx, unsigned long long curTx, unsigned long long decayMs) {
   if (!w->seen) {
      /* First observation: record the cumulative counters and the current
       * time as the baseline, so the rate starts at zero rather than
       * absorbing bytes accumulated since tracking began. */
      w->seen = true;
      w->last_rx_bytes = curRx;
      w->last_tx_bytes = curTx;
      w->last_scan_ms = now;
      w->rx_bps = 0;
      w->tx_bps = 0;
      return;
   }

   /* A cumulative counter that went backwards means the tracking state was
    * reset elsewhere (dropped map entry, PID reuse, readahead counted in
    * read_bytes before the corresponding rchar). The previous baseline no
    * longer applies, so re-seed instead of trusting a bogus delta that would
    * surface as a huge rate. */
   if (curRx < w->last_rx_bytes || curTx < w->last_tx_bytes) {
      w->last_rx_bytes = curRx;
      w->last_tx_bytes = curTx;
      w->last_scan_ms = now;
      w->rx_bps = 0;
      w->tx_bps = 0;
      return;
   }

   /* Exponential moving average of the instantaneous rate between scans. A
    * new value is emitted on every scan, so updates start at the second scan
    * of a fresh row and the display never keeps a stale rate. The smoothing
    * factor is derived from the elapsed scan interval and the update period
    * (decayMs), so a finished burst decays over a few UI updates regardless
    * of the scan rate. */
   const unsigned long long dt = saturatingSub(now, w->last_scan_ms);
   if (!dt) {
      /* No time elapsed since the last scan; keep the previously displayed rate. */
      return;
   }

   const double instRx = saturatingSub(curRx, w->last_rx_bytes) * /*ms to s*/1000. / (double) dt;
   const double instTx = saturatingSub(curTx, w->last_tx_bytes) * /*ms to s*/1000. / (double) dt;
   const double alpha = 1.0 - exp(-(double) dt / (double) decayMs);
   w->rx_bps += alpha * (instRx - w->rx_bps);
   w->tx_bps += alpha * (instTx - w->tx_bps);

   /* A finished burst leaves a long exponential tail of sub-displayable
    * values; once the counters stop moving and the smoothed rate is below
    * the display floor, it is snapped to zero. */
   if (instRx <= 0.0 && w->rx_bps < NET_RATE_ZERO_FLOOR_BPS)
      w->rx_bps = 0;
   if (instTx <= 0.0 && w->tx_bps < NET_RATE_ZERO_FLOOR_BPS)
      w->tx_bps = 0;

   w->last_rx_bytes = curRx;
   w->last_tx_bytes = curTx;
   w->last_scan_ms = now;
}

/* Per-process network rates come from three sources, applied in priority
 * order:
 *
 *   1. eBPF kprobes (exact, no marker)     - LinuxProcessTable_readNetIO
 *   2. NETLINK_SOCK_DIAG (concise, "+")    - NetLinkNet
 *   3. read(2)/write(2) guesstimate ("~")  - LinuxProcessTable_readIoFile
 *
 * LinuxProcessTable_readIoFile has already stored the lowest-priority
 * estimate in lp->net_rate_*; each higher tier below overrides it only if it
 * is actually available. Therefore every scan attributes a process from
 * exactly one source, reflecting the fallback chain. All tiers feed their
 * cumulative counters through the shared exponential moving average
 * (LinuxProcess_updateNetRateWindow), so the produced rates use the same
 * time base and are directly comparable in magnitude. */
static void LinuxProcessTable_readNetIO(LinuxProcess* lp, const Machine* host) {
   if (NetMonitor_isActive()) {
      /* Tier 1, eBPF: exact tcp_recvmsg/tcp_sendmsg counters. Map entries are
       * keyed by thread group id, so every row of a process (main task and
       * userland threads) shows the same process-level rate; a missing entry
       * means the process has not sent or received anything. */
      NetIOData netData;
      if (!NetMonitor_getNetIO(Process_getThreadGroup(&lp->super), &netData)) {
         lp->net_rate_rx_bps = 0;
         lp->net_rate_tx_bps = 0;
         return;
      }

      LinuxProcess_updateNetRateWindow(&lp->netBpf, host, netData.rxBytes, netData.txBytes);
      lp->net_rate_rx_bps = lp->netBpf.rx_bps;
      lp->net_rate_tx_bps = lp->netBpf.tx_bps;
      return;
   }

   if (NetLinkNet_isActive()) {
      /* Tier 2, NETLINK_SOCK_DIAG: socket-level tcp_info byte counters, used
       * when eBPF is unavailable. TCP bandwidth matches the eBPF scale; the
       * UDP/ICMP socket-buffer queue levels only give a lower bound. */
      pid_t tgid = Process_getThreadGroup(&lp->super);
      unsigned long long rx, tx;
      if (!NetLinkNet_getNetBytes(tgid, &rx, &tx)) {
         if (NetLinkNet_isProcessUnreadable(tgid)) {
            lp->net_rate_rx_bps = NAN;
            lp->net_rate_tx_bps = NAN;
         } else {
            lp->net_rate_rx_bps = 0;
            lp->net_rate_tx_bps = 0;
         }
         return;
      }

      LinuxProcess_updateNetRateWindow(&lp->netNl, host, rx, tx);
      lp->net_rate_rx_bps = lp->netNl.rx_bps;
      lp->net_rate_tx_bps = lp->netNl.tx_bps;
   }

   /* Tier 3, read(2)/write(2) guesstimate: the value stored by
    * LinuxProcessTable_readIoFile is kept unchanged. */
}

typedef struct LibraryData_ {
   uint64_t size;
   bool exec;
} LibraryData;

static void LinuxProcessTable_calcLibSize_helper(ATTR_UNUSED ht_key_t key, void* value, void* data) {
   if (!data)
      return;

   if (!value)
      return;

   const LibraryData* v = (const LibraryData*)value;
   uint64_t* d = (uint64_t*)data;
   if (!v->exec)
      return;

   *d += v->size;
}

/*
 * Read /proc/<pid>/maps (process-shared data)
 */
static void LinuxProcessTable_readMaps(LinuxProcess* process, openat_arg_t procFd, const LinuxMachine* host, bool calcSize, bool checkDeletedLib) {
   Process* proc = (Process*)process;

   proc->usesDeletedLib = false;

   FILE* mapsfile = fopenat(procFd, "maps", "r");
   if (!mapsfile)
      return;

   Hashtable* ht = NULL;
   if (calcSize)
      ht = Hashtable_new(64, true);

   char buffer[1024];
   while (fgets(buffer, sizeof(buffer), mapsfile)) {
      uint64_t map_start;
      uint64_t map_end;
      bool map_execute;
      uint64_t map_devmaj;
      uint64_t map_devmin;
      uint64_t map_inode;

      // Short circuit test: Look for a slash
      if (!strchr(buffer, '/'))
         continue;

      // Parse format: "%Lx-%Lx %4s %x %2x:%2x %Ld"
      char* readptr = buffer;

      map_start = fast_strtoull_hex(&readptr, 16);
      if ('-' != *readptr++)
         continue;

      map_end = fast_strtoull_hex(&readptr, 16);
      if (' ' != *readptr++)
         continue;

      if (!readptr[0] || !readptr[1] || !readptr[2] || !readptr[3])
         continue;

      map_execute = (readptr[2] == 'x');
      readptr += 4;
      if (' ' != *readptr++)
         continue;

      while (*readptr > ' ')
         readptr++; // Skip parsing this hex value
      if (' ' != *readptr++)
         continue;

      map_devmaj = fast_strtoull_hex(&readptr, 4);
      if (':' != *readptr++)
         continue;

      map_devmin = fast_strtoull_hex(&readptr, 4);
      if (' ' != *readptr++)
         continue;

      //Minor shortcut: Once we know there's no file for this region, we skip
      if (!map_devmaj && !map_devmin)
         continue;

      map_inode = fast_strtoull_dec(&readptr, 0);
      if (!map_inode)
         continue;

      if (calcSize) {
         LibraryData* libdata = Hashtable_get(ht, (ht_key_t)map_inode);
         if (!libdata) {
            libdata = xCalloc(1, sizeof(LibraryData));
            Hashtable_put(ht, (ht_key_t)map_inode, libdata);
         }

         libdata->size += map_end - map_start;
         libdata->exec |= map_execute;
      }

      if (checkDeletedLib && map_execute && !proc->usesDeletedLib) {
         while (*readptr == ' ')
            readptr++;

         if (*readptr != '/')
            continue;

         if (String_startsWith(readptr, "/memfd:"))
            continue;

         /* Virtualbox maps /dev/zero for memory allocation. That results in
          * false positive, so ignore. */
         if (String_eq(readptr, "/dev/zero (deleted)\n"))
            continue;

         if (strstr(readptr, " (deleted)\n")) {
            proc->usesDeletedLib = true;
            if (!calcSize)
               break;
         }
      }
   }

   fclose(mapsfile);

   if (calcSize) {
      uint64_t total_size = 0;
      Hashtable_foreach(ht, LinuxProcessTable_calcLibSize_helper, &total_size);

      Hashtable_delete(ht);

      process->m_lrs = total_size / host->pageSize;
   }
}

/*
 * Read /proc/<pid>/statm (process-shared data)
 */
static bool LinuxProcessTable_readStatmFile(LinuxProcess* process, openat_arg_t procFd, const LinuxMachine* host, const LinuxProcess* mainTask) {
   if (mainTask) {
      process->super.m_virt     = mainTask->super.m_virt;
      process->super.m_resident = mainTask->super.m_resident;
      process->m_share          = mainTask->m_share;
      process->m_priv           = mainTask->m_priv;
      process->m_trs            = mainTask->m_trs;
      process->m_drs            = mainTask->m_drs;
      return true;
   }

   char statmdata[128] = {0};

   if (Compat_readfileat(procFd, "statm", statmdata, sizeof(statmdata)) < 1) {
      return false;
   }

   long int dummy, dummy2;

   int r = sscanf(statmdata, "%ld %ld %ld %ld %ld %ld %ld",
                  &process->super.m_virt,
                  &process->super.m_resident,
                  &process->m_share,
                  &process->m_trs,
                  &dummy, /* unused since Linux 2.6; always 0 */
                  &process->m_drs,
                  &dummy2); /* unused since Linux 2.6; always 0 */

   if (r == 7) {
      process->super.m_virt *= host->pageSizeKB;
      process->super.m_resident *= host->pageSizeKB;

      process->m_priv = process->super.m_resident - (process->m_share * host->pageSizeKB);
   }

   return r == 7;
}

/*
 * Read /proc/<pid>/smaps (process-shared data)
 */
static bool LinuxProcessTable_readSmapsFile(LinuxProcess* process, openat_arg_t procFd, bool haveSmapsRollup) {
   //http://elixir.free-electrons.com/linux/v4.10/source/fs/proc/task_mmu.c#L719
   //kernel will return data in chunks of size PAGE_SIZE or less.
   FILE* fp = fopenat(procFd, haveSmapsRollup ? "smaps_rollup" : "smaps", "r");
   if (!fp) {
      process->m_pss   = ULLONG_MAX;
      process->m_swap  = ULLONG_MAX;
      process->m_psswp = ULLONG_MAX;
      process->m_epss  = ULLONG_MAX;
      return false;
   }

   process->m_pss   = 0;
   process->m_swap  = 0;
   process->m_psswp = 0;
   process->m_epss  = 0;

   char buffer[256];
   while (fgets(buffer, sizeof(buffer), fp)) {
      if (!strchr(buffer, '\n')) {
         // Partial line, skip to end of this line
         if (!skipEndOfLine(fp)) {
            process->m_pss   = ULLONG_MAX;
            process->m_swap  = ULLONG_MAX;
            process->m_psswp = ULLONG_MAX;
            process->m_epss  = ULLONG_MAX;
            fclose(fp);
            return false;
         }

      }

      if (String_startsWith(buffer, "Pss:")) {
         process->m_pss += strtoull(buffer + 4, NULL, 10);
      } else if (String_startsWith(buffer, "Swap:")) {
         process->m_swap += strtoull(buffer + 5, NULL, 10);
      } else if (String_startsWith(buffer, "SwapPss:")) {
         process->m_psswp += strtoull(buffer + 8, NULL, 10);
      }
   }

   if (ferror(fp)) {
      process->m_pss   = ULLONG_MAX;
      process->m_swap  = ULLONG_MAX;
      process->m_psswp = ULLONG_MAX;
      process->m_epss  = ULLONG_MAX;
      fclose(fp);
      return false;
   }

   process->m_epss = process->m_pss + process->m_psswp;

   fclose(fp);
   return true;
}

/*
 * Read /proc/<pid>/cgroup (thread-specific data)
 */
static void LinuxProcessTable_readCGroupFile(LinuxProcess* process, openat_arg_t procFd) {
   FILE* file = fopenat(procFd, "cgroup", "r");
   if (!file) {
      if (process->cgroup) {
         free(process->cgroup);
         process->cgroup = NULL;
      }
      if (process->cgroup_short) {
         free(process->cgroup_short);
         process->cgroup_short = NULL;
      }
      if (process->container_short) {
         free(process->container_short);
         process->container_short = NULL;
      }
      return;
   }
   char output[PROC_LINE_LENGTH + 1];
   output[0] = '\0';
   char* at = output;
   size_t left = PROC_LINE_LENGTH;
   while (!feof(file) && left > 0) {
      char buffer[PROC_LINE_LENGTH + 1];
      const char* ok = fgets(buffer, PROC_LINE_LENGTH, file);
      if (!ok)
         break;

      const char* group = buffer;
      for (size_t i = 0; i < 2; i++) {
         group = String_strchrnul(group, ':');
         if (!*group)
            break;
         group++;
      }

      const char* eol = String_strchrnul(group, '\n');
      char* eol_w = &buffer[eol - buffer];
      *eol_w = '\0';

      if (at != output) {
         *at = ';';
         at++;
         left--;
      }

      int wrote = snprintf(at, left, "%s", group);
      if (wrote < 0 || (size_t)wrote >= left) {
         // Output was truncated, we are done
         break;
      }

      at += (size_t)wrote;
      left -= (size_t)wrote;
   }
   fclose(file);

   bool changed = !process->cgroup || !String_eq(process->cgroup, output);

   Row_updateFieldWidth(CGROUP, strlen(output));
   free_and_xStrdup(&process->cgroup, output);

   if (!changed) {
      if (process->cgroup_short) {
         Row_updateFieldWidth(CCGROUP, strlen(process->cgroup_short));
      } else {
         //CCGROUP is alias to normal CGROUP if shortening fails
         Row_updateFieldWidth(CCGROUP, strlen(process->cgroup));
      }
      if (process->container_short) {
         Row_updateFieldWidth(CONTAINER, strlen(process->container_short));
      } else {
         Row_updateFieldWidth(CONTAINER, strlen("N/A"));
      }
      return;
   }

   char* cgroup_short = CGroup_filterName(process->cgroup);
   if (cgroup_short) {
      Row_updateFieldWidth(CCGROUP, strlen(cgroup_short));
      free_and_xStrdup(&process->cgroup_short, cgroup_short);
      free(cgroup_short);
   } else {
      //CCGROUP is alias to normal CGROUP if shortening fails
      Row_updateFieldWidth(CCGROUP, strlen(process->cgroup));
      free(process->cgroup_short);
      process->cgroup_short = NULL;
   }

   char* container_short = CGroup_filterContainer(process->cgroup);
   if (container_short) {
      Row_updateFieldWidth(CONTAINER, strlen(container_short));
      free_and_xStrdup(&process->container_short, container_short);
      free(container_short);
   } else {
      //CONTAINER is just "N/A" if shortening fails
      Row_updateFieldWidth(CONTAINER, strlen("N/A"));
      free(process->container_short);
      process->container_short = NULL;
   }
}

/*
 * Read /proc/<pid>/oom_score (process-shared data)
 */
static void LinuxProcessTable_readOomData(LinuxProcess* process, openat_arg_t procFd, const LinuxProcess* mainTask) {
   if (mainTask) {
      process->oom = mainTask->oom;
      return;
   }

   char buffer[PROC_LINE_LENGTH + 1] = {0};

   process->oom = UINT_MAX;
   ssize_t oomRead = Compat_readfileat(procFd, "oom_score", buffer, sizeof(buffer));
   if (oomRead < 1) {
      return;
   }

   char* oomPtr = buffer;
   uint64_t oom = fast_strtoull_dec(&oomPtr, oomRead);
   if (*oomPtr && *oomPtr != '\n' && *oomPtr != ' ') {
      return;
   }

   if (oom > UINT_MAX) {
      return;
   }

   process->oom = (unsigned int)oom;
}

/*
 * Read /proc/<pid>/autogroup (process-shared data)
 */
static void LinuxProcessTable_readAutogroup(LinuxProcess* process, openat_arg_t procFd, const LinuxProcess* mainTask) {
   if (mainTask) {
      process->autogroup_id = mainTask->autogroup_id;
      process->autogroup_nice = mainTask->autogroup_nice;
      return;
   }

   process->autogroup_id = -1;

   char autogroup[64]; // space for two numeric values and fixed length strings
   ssize_t amtRead = Compat_readfileat(procFd, "autogroup", autogroup, sizeof(autogroup));
   if (amtRead < 0)
      return;

   long int identity;
   int nice;
   int ok = sscanf(autogroup, "/autogroup-%ld nice %d", &identity, &nice);
   if (ok == 2) {
      process->autogroup_id = identity;
      process->autogroup_nice = nice;
   }
}

/*
 * Read /proc/<pid>/attr/current (process-shared data)
 */
static void LinuxProcessTable_readSecattrData(LinuxProcess* process, openat_arg_t procFd, const LinuxProcess* mainTask) {
   if (mainTask) {
      const char* mainSecAttr = mainTask->secattr;
      if (mainSecAttr) {
         free_and_xStrdup(&process->secattr, mainSecAttr);
      } else {
         free(process->secattr);
         process->secattr = NULL;
      }
      return;
   }

   char buffer[PROC_LINE_LENGTH + 1] = {0};

   ssize_t attrdata = Compat_readfileat(procFd, "attr/current", buffer, sizeof(buffer));
   if (attrdata < 1) {
      free(process->secattr);
      process->secattr = NULL;
      return;
   }

   char* newline = strchr(buffer, '\n');
   if (newline) {
      *newline = '\0';
   }

   Row_updateFieldWidth(SECATTR, strlen(buffer));

   free_and_xStrdup(&process->secattr, buffer);
}

/*
 * Read /proc/<pid>/cwd (process-shared data)
 */
static void LinuxProcessTable_readCwd(LinuxProcess* process, openat_arg_t procFd, const LinuxProcess* mainTask) {
   if (mainTask) {
      const char* mainCwd = mainTask->super.procCwd;
      if (mainCwd) {
         free_and_xStrdup(&process->super.procCwd, mainCwd);
      } else {
         free(process->super.procCwd);
         process->super.procCwd = NULL;
      }
      return;
   }

   char pathBuffer[PATH_MAX + 1] = {0};

#if defined(HAVE_READLINKAT) && defined(HAVE_OPENAT)
   ssize_t r = readlinkat(procFd, "cwd", pathBuffer, sizeof(pathBuffer) - 1);
#else
   ssize_t r = Compat_readlink(procFd, "cwd", pathBuffer, sizeof(pathBuffer) - 1);
#endif

   if (r < 0) {
      free(process->super.procCwd);
      process->super.procCwd = NULL;
      return;
   }

   pathBuffer[r] = '\0';

   free_and_xStrdup(&process->super.procCwd, pathBuffer);
}

/*
 * Read /proc/<pid>/exe (process-shared data)
 */
static void LinuxProcessList_readExe(Process* process, openat_arg_t procFd, const LinuxProcess* mainTask) {
   if (mainTask) {
      Process_updateExe(process, mainTask->super.procExe);
      process->procExeDeleted = mainTask->super.procExeDeleted;
      return;
   }

   char filename[PATH_MAX + 1];

#if defined(HAVE_READLINKAT) && defined(HAVE_OPENAT)
   ssize_t amtRead = readlinkat(procFd, "exe", filename, sizeof(filename) - 1);
#else
   ssize_t amtRead = Compat_readlink(procFd, "exe", filename, sizeof(filename) - 1);
#endif
   if (amtRead > 0) {
      filename[amtRead] = 0;
      if (!process->procExe ||
          (!process->procExeDeleted && !String_eq(filename, process->procExe)) ||
          process->procExeDeleted) {

         const char* deletedMarker = " (deleted)";
         const size_t markerLen = strlen(deletedMarker);
         const size_t filenameLen = strlen(filename);

         if (filenameLen > markerLen) {
            bool oldExeDeleted = process->procExeDeleted;

            process->procExeDeleted = String_eq(filename + filenameLen - markerLen, deletedMarker);

            if (process->procExeDeleted)
               filename[filenameLen - markerLen] = '\0';

            if (oldExeDeleted != process->procExeDeleted)
               process->mergedCommand.lastUpdate = 0;
         }

         Process_updateExe(process, filename);
      }
   } else if (process->procExe) {
      Process_updateExe(process, NULL);
      process->procExeDeleted = false;
   }
}

/*
 * Helper function to read a file with dynamic buffer allocation.
 * Returns the buffer and sets *amtRead to bytes read. Caller must free the buffer in the success case.
 * Returns NULL on error.
 */
static char* readFileDynamic(openat_arg_t procFd, const char* filename, ssize_t* amtRead) {
   size_t bufferSize = 512;
   char* buffer = xMalloc(bufferSize);

   *amtRead = Compat_readfileat(procFd, filename, buffer, bufferSize);

   // If buffer was full, the file might be larger, so retry with a bigger buffer
   // Limit to MAX_CMDLINE_BUFFER_SIZE to prevent excessive memory allocation
   while (*amtRead > 0 && (size_t)*amtRead == bufferSize - 1 && bufferSize < MAX_CMDLINE_BUFFER_SIZE) {
      bufferSize *= 2;
      buffer = xRealloc(buffer, bufferSize);
      *amtRead = Compat_readfileat(procFd, filename, buffer, bufferSize);
   }

   if (*amtRead <= 0) {
      free(buffer);
      return NULL;
   }

   return buffer;
}

/*
 * Turn a raw, NUL separated argument vector into the command line of the
 * process, locating the basename of argv[0] for highlighting.
 * The buffer is modified in place and must have room for amtRead + 1 bytes.
 */
static void LinuxProcessTable_updateCmdlineFromBuffer(Process* process, char* command, ssize_t amtRead) {
   size_t tokenEnd = (size_t)-1;
   size_t tokenStart = (size_t)-1;
   size_t lastChar = 0;
   bool argSepNUL = false;
   bool argSepSpace = false;

   for (size_t i = 0; i < (size_t)amtRead; i++) {
      const char argChar = command[i];

      /* newline used as delimiter - when forming the mergedCommand, newline is
       * converted to space by Process_makeCommandStr */
      if (argChar == '\n') {
         /* Set to some other non-printable character */
         command[i] = '\r';
         continue;
      }

      if (argChar == '\0') {
         command[i] = '\n';

         // Set tokenEnd to the NUL byte
         if (tokenEnd == (size_t)-1) {
            tokenEnd = i;
         }

         continue;
      }

      // If this is true, there's a NUL byte in the middle of command
      if (tokenEnd != (size_t)-1) {
         argSepNUL = true;
      }

      /* Record some information for the argument parsing heuristic below. */
      if (argChar <= ' ') {
         argSepSpace = true;
      }

      /* Detect the last / before the end of the token as
       * the start of the basename in cmdline, see Process_writeCommand */
      if (argChar == '/' && tokenEnd == (size_t)-1) {
         tokenStart = i + 1;
      }

      lastChar = i;
   }

   command[lastChar + 1] = '\0';

   if (!argSepNUL && argSepSpace) {
      /* Argument parsing heuristic.
       *
       * This heuristic is used for processes that rewrite their command line.
       * Normally the command line is split by using NUL bytes between each argument.
       * But some programs like chrome flatten this using spaces.
       *
       * This heuristic tries its best to undo this loss of information.
       * To achieve this, we treat every character <= 32 as argument separators
       * (i.e. all of ASCII control sequences and space).
       * We then search for the basename of the cmdline in the first argument we found that way.
       * As path names may contain we try to cross-validate if the path we got that way exists.
       */

      tokenStart = (size_t)-1;
      tokenEnd = (size_t)-1;

      size_t exeLen = process->procExe ? strlen(process->procExe) : 0;

      if (process->procExe && String_startsWith(command, process->procExe) &&
         exeLen < lastChar && command[exeLen] <= ' ') {
         tokenStart = process->procExeBasenameOffset;
         tokenEnd = exeLen;
      }

      // From initial scan we know there's at least one space.
      // Check if that's part of a filename for an existing file.
      else if (Compat_faccessat(AT_FDCWD, command, F_OK, AT_SYMLINK_NOFOLLOW) != 0) {
         // If we reach here the path does not exist.
         // Thus begin searching for the part of it that actually does.
         size_t tokenArg0Start = (size_t)-1;

         for (size_t i = 0; i <= lastChar; i++) {
            const char cmdChar = command[i];

            /* Any ASCII control or space used as delimiter */
            if (cmdChar <= ' ') {
               if (tokenEnd != (size_t)-1) {
                  // Split on every further separator, regardless of path correctness
                  command[i] = '\n';
                  continue;
               }

               // Found our first argument
               command[i] = '\0';

               bool found = Compat_faccessat(AT_FDCWD, command, F_OK, AT_SYMLINK_NOFOLLOW) == 0;

               // Restore if this wasn't it
               command[i] = found ? '\n' : cmdChar;

               if (found)
                  tokenEnd = i;
               if (tokenArg0Start == (size_t)-1)
                  tokenArg0Start = tokenStart == (size_t)-1 ? 0 : tokenStart;

               continue;
            }

            if (tokenEnd != (size_t)-1) {
               continue;
            }

            if (cmdChar == '/') {
               // Normal path separator
               tokenStart = i + 1;
            } else if (cmdChar == '\\' && (tokenStart == (size_t)-1 || tokenStart == 0 || command[tokenStart - 1] == '\\')) {
               // Windows Path separator (WINE)
               tokenStart = i + 1;
            } else if (cmdChar == ':' && (command[i + 1] != '/' && command[i + 1] != '\\')) {
               // Colon not part of a Windows Path
               tokenEnd = i;
            } else if (tokenStart == (size_t)-1) {
               // Relative path
               tokenStart = i;
            }
         }

         if (tokenEnd == (size_t)-1) {
            tokenStart = tokenArg0Start;

            // No token delimiter found, forcibly split
            for (size_t i = 0; i <= lastChar; i++) {
               if (command[i] <= ' ') {
                  command[i] = '\n';
                  if (tokenEnd == (size_t)-1) {
                     tokenEnd = i;
                  }
               }
            }
         }
      }

      /* Some command lines are hard to parse, like
       *   file.so [kdeinit5] file local:/run/user/1000/klauncherdqbouY.1.slave-socket local:/run/user/1000/kded5TwsDAx.1.slave-socket
       * Reset if start is behind end.
       */
      if (tokenStart >= tokenEnd) {
         tokenStart = (size_t)-1;
         tokenEnd = (size_t)-1;
      }
   }

   if (tokenStart == (size_t)-1) {
      tokenStart = 0;
   }

   if (tokenEnd == (size_t)-1) {
      tokenEnd = lastChar + 1;
   }

   Process_updateCmdline(process, command, tokenStart, tokenEnd);
}

/*
 * Read /proc/<pid>/cmdline (process-shared data)
 */
static bool LinuxProcessTable_readCmdlineFile(Process* process, openat_arg_t procFd, const LinuxProcess* mainTask) {
   LinuxProcessList_readExe(process, procFd, mainTask);

   ssize_t amtRead;
   char* command = readFileDynamic(procFd, "cmdline", &amtRead);
   if (!command)
      return false;

   LinuxProcessTable_updateCmdlineFromBuffer(process, command, amtRead);

   free(command);
   return true;
}

/*
 * Read /proc/<pid>/comm (thread-specific data)
 */
static void LinuxProcessList_readComm(Process* process, openat_arg_t procFd) {
   ssize_t amtRead;
   char* command = readFileDynamic(procFd, "comm", &amtRead);

   if (command) {
      command[amtRead - 1] = '\0';
      Process_updateComm(process, command);
      free(command);
   } else {
      Process_updateComm(process, NULL);
   }
}

static char* LinuxProcessTable_updateTtyDevice(TtyDriver* ttyDrivers, unsigned long int tty_nr) {
   unsigned int maj = major(tty_nr);
   unsigned int min = minor(tty_nr);

   int i = -1;
   for (;;) {
      i++;
      if ((!ttyDrivers[i].path) || maj < ttyDrivers[i].major) {
         break;
      }
      if (maj > ttyDrivers[i].major) {
         continue;
      }
      if (min < ttyDrivers[i].minorFrom) {
         break;
      }
      if (min > ttyDrivers[i].minorTo) {
         continue;
      }

      unsigned int idx = min - ttyDrivers[i].minorFrom;

      struct stat sb;

      for (;;) {
         char* fullPath = NULL;
         size_t fullPathLen = xAsprintf(&fullPath, "%s/%d", ttyDrivers[i].path, idx);
         int err = stat(fullPath, &sb);
         if (err == 0 && major(sb.st_rdev) == maj && minor(sb.st_rdev) == min) {
            return fullPath;
         }

         xSnprintf(fullPath, fullPathLen + 1, "%s%d", ttyDrivers[i].path, idx);
         err = stat(fullPath, &sb);
         if (err == 0 && major(sb.st_rdev) == maj && minor(sb.st_rdev) == min) {
            return fullPath;
         }
         free(fullPath);

         if (idx == min) {
            break;
         }

         idx = min;
      }

      int err = stat(ttyDrivers[i].path, &sb);
      if (err == 0 && tty_nr == sb.st_rdev) {
         return xStrdup(ttyDrivers[i].path);
      }
   }

   char* out = NULL;
   xAsprintf(&out, "/dev/%u:%u", maj, min);
   return out;
}

static bool isOlderThan(const Process* proc, unsigned int seconds) {
   const Machine* host = proc->super.host;

   assert(host->realtimeMs > 0);

   /* Starttime might not yet be parsed */
   if (proc->starttime_ctime <= 0)
      return false;

   uint64_t realtime = host->realtimeMs / 1000;

   if (realtime < (uint64_t)proc->starttime_ctime)
      return false;

   return realtime - proc->starttime_ctime > seconds;
}

static bool LinuxProcessTable_recurseProcTree(LinuxProcessTable* this, openat_arg_t parentFd, const LinuxMachine* lhost, const char* dirname, const LinuxProcess* mainTask) {
   ProcessTable* pt = (ProcessTable*) this;
   const Machine* host = &lhost->super;
   const Settings* settings = host->settings;
   const ScreenSettings* ss = settings->ss;
   const struct dirent* entry;

   /* set runningTasks from /proc/stat (from Machine_scanCPUTime) */
   pt->runningTasks = lhost->runningTasks;

#ifdef HAVE_OPENAT
   int dirFd = openat(parentFd, dirname, O_RDONLY | O_DIRECTORY | O_NOFOLLOW);
   if (dirFd < 0)
      return false;
   DIR* dir = fdopendir(dirFd);
#else
   char dirFd[4096];
   xSnprintf(dirFd, sizeof(dirFd), "%s/%s", parentFd, dirname);
   DIR* dir = opendir(dirFd);
#endif
   if (!dir) {
      Compat_openatArgClose(dirFd);
      return false;
   }

   const bool hideKernelThreads = settings->hideKernelThreads;
   const bool hideUserlandThreads = settings->hideUserlandThreads;
   const bool hideRunningInContainer = settings->hideRunningInContainer;
   while ((entry = readdir(dir)) != NULL) {
      const char* name = entry->d_name;

      // Ignore all non-directories
      if (entry->d_type != DT_DIR && entry->d_type != DT_UNKNOWN) {
         continue;
      }

      // The RedHat kernel hides threads with a dot.
      // I believe this is non-standard.
      if (name[0] == '.') {
         name++;
      }

      // Just skip all non-number directories.
      if (name[0] < '0' || name[0] > '9') {
         continue;
      }

      // filename is a number: process directory
      pid_t pid = strtopid(name);
      if (pid == 0)
         continue;

      // Skip task directory of main thread
      if (mainTask && pid == Process_getPid(&mainTask->super))
         continue;

#ifdef HAVE_OPENAT
      int procFd = openat(dirFd, entry->d_name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW);
      if (procFd < 0)
         continue;
#else
      char procFd[4096];
      xSnprintf(procFd, sizeof(procFd), "%s/%s", dirFd, entry->d_name);
#endif

      bool preExisting;
      Process* proc = ProcessTable_getProcess(pt, pid, &preExisting, LinuxProcess_new);
      LinuxProcess* lp = (LinuxProcess*) proc;

      Process_setThreadGroup(proc, mainTask ? Process_getPid(&mainTask->super) : pid);
      proc->isUserlandThread = Process_getPid(proc) != Process_getThreadGroup(proc);
      assert(proc->isUserlandThread == (mainTask != NULL));

      /*
       * These conditions will not trigger on first occurrence, cause we need to
       * add the process to the ProcessTable and do all one time scans
       * (e.g. parsing the cmdline to detect a kernel thread)
       * But it will short-circuit subsequent scans.
       */
      if (preExisting && hideKernelThreads && Process_isKernelThread(proc)) {
         proc->super.updated = true;
         proc->super.show = false;
         pt->kernelThreads++;
         pt->totalTasks++;
         Compat_openatArgClose(procFd);
         continue;
      }
      if (preExisting && hideUserlandThreads && Process_isUserlandThread(proc)) {
         proc->super.updated = true;
         proc->super.show = false;
         pt->userlandThreads++;
         pt->totalTasks++;
         Compat_openatArgClose(procFd);
         continue;
      }
      if (preExisting && hideRunningInContainer && proc->isRunningInContainer == TRI_ON) {
         if (!mainTask)
            LinuxProcessTable_recurseProcTree(this, procFd, lhost, "task", lp);
         proc->super.updated = true;
         proc->super.show = false;
         Compat_openatArgClose(procFd);
         continue;
      }

      const bool scanMainThread = !hideUserlandThreads && !Process_isKernelThread(proc) && !mainTask;

      if (!LinuxProcessTable_readStatmFile(lp, procFd, lhost, mainTask))
         goto errorReadingProcess;

      {
         bool prev = proc->usesDeletedLib;

         if (!proc->isKernelThread && !proc->isUserlandThread &&
             ((ss->flags & PROCESS_FLAG_LINUX_LRS_FIX) || (settings->highlightDeletedExe && !proc->procExeDeleted && isOlderThan(proc, 10)))) {

            // Check if we really should recalculate the M_LRS value for this process
            uint64_t passedTimeInMs = host->realtimeMs - lp->last_mlrs_calctime;

            uint64_t recheck = ((uint64_t)rand()) % 2048;

            if (passedTimeInMs > recheck) {
               lp->last_mlrs_calctime = host->realtimeMs;
               LinuxProcessTable_readMaps(lp, procFd, lhost, ss->flags & PROCESS_FLAG_LINUX_LRS_FIX, settings->highlightDeletedExe);
            }
         } else {
            /* Copy from process structure in threads and reset if setting got disabled */
            proc->usesDeletedLib = (proc->isUserlandThread && mainTask) ? mainTask->super.usesDeletedLib : false;
            lp->m_lrs = (proc->isUserlandThread && mainTask) ? mainTask->m_lrs : 0;
         }

         if (prev != proc->usesDeletedLib)
            proc->mergedCommand.lastUpdate = 0;
      }

      char statCommand[MAX_NAME + 1];
      unsigned long long int lasttimes = (lp->utime + lp->stime);
      unsigned long int last_tty_nr = proc->tty_nr;
      if (!LinuxProcessTable_readStatFile(lp, procFd, lhost, scanMainThread, statCommand, sizeof(statCommand)))
         goto errorReadingProcess;

      if (lp->flags & PF_KTHREAD) {
         proc->isKernelThread = true;
      }

      if (last_tty_nr != proc->tty_nr && this->ttyDrivers) {
         free(proc->tty_name);
         proc->tty_name = LinuxProcessTable_updateTtyDevice(this->ttyDrivers, proc->tty_nr);
      }

      proc->percent_cpu = NAN;
      /* lhost->period might be 0 after system sleep */
      if (lhost->period > 0.0) {
         float percent_cpu = saturatingSub(lp->utime + lp->stime, lasttimes) / lhost->period * 100.0;
         proc->percent_cpu = MINIMUM(percent_cpu, host->activeCPUs * 100.0F);
      }
      proc->percent_mem = proc->m_resident / (double)(host->totalMem) * 100.0;
      Process_updateCPUFieldWidths(proc->percent_cpu);

      if (!LinuxProcessTable_updateUser(host, proc, procFd, mainTask))
         goto errorReadingProcess;

      /* Check if the process is inside a different PID namespace. */
      if (!LinuxProcessTable_classifyContainer(
         proc, procFd,
         (ss->flags & PROCESS_FLAG_LINUX_CTXT) != 0,
         hideRunningInContainer || (ss->flags & PROCESS_FLAG_LINUX_CONTAINER) != 0
      ))
         goto errorReadingProcess;

      if (!preExisting) {

         if (proc->isKernelThread) {
            Process_updateCmdline(proc, NULL, 0, 0);
         } else {
            if (!LinuxProcessTable_readCmdlineFile(proc, procFd, mainTask)) {
               Process_updateCmdline(proc, statCommand, 0, strlen(statCommand));
            }
            LinuxProcessList_readComm(proc, procFd);
         }

         Process_fillStarttimeBuffer(proc);

         ProcessTable_add(pt, proc);
      } else {
         /* Rows added from eBPF events only know a possibly truncated command line */
         if ((settings->updateProcessNames || lp->fromEvent) && proc->state != ZOMBIE) {
            if (proc->isKernelThread) {
               Process_updateCmdline(proc, NULL, 0, 0);
            } else {
               if (!LinuxProcessTable_readCmdlineFile(proc, procFd, mainTask)) {
                  Process_updateCmdline(proc, statCommand, 0, strlen(statCommand));
               }
               LinuxProcessList_readComm(proc, procFd);
            }
         }
         lp->fromEvent = false;
      }

      /*
       * Section gathering non-critical information that is independent from
       * each other.
       */

      /* Gather permitted capabilities (thread-specific data) for non-root process. */
      if (proc->st_uid != 0 && proc->elevated_priv != TRI_OFF) {
         struct __user_cap_header_struct header = { .version = _LINUX_CAPABILITY_VERSION_3, .pid = Process_getPid(proc) };
         struct __user_cap_data_struct data;

         long res = syscall(SYS_capget, &header, &data);
         if (res == 0) {
            proc->elevated_priv = (data.permitted != 0) ? TRI_ON : TRI_OFF;
         } else {
            proc->elevated_priv = TRI_OFF;
         }
      }

      if (ss->flags & PROCESS_FLAG_LINUX_CGROUP)
         LinuxProcessTable_readCGroupFile(lp, procFd);

      if ((ss->flags & PROCESS_FLAG_LINUX_SMAPS) && !Process_isKernelThread(proc)) {
         if (!mainTask) {
            // Read smaps file of each process only every second pass to improve performance
            static int smaps_flag = 0;
            if ((pid & 1) == smaps_flag) {
               LinuxProcessTable_readSmapsFile(lp, procFd, this->haveSmapsRollup);
            }
            if (pid == 1) {
               smaps_flag = !smaps_flag;
            }
         } else {
            lp->m_pss   = mainTask->m_pss;
            lp->m_swap  = mainTask->m_swap;
            lp->m_psswp = mainTask->m_psswp;
            lp->m_epss  = mainTask->m_epss;
         }
      }

      if (ss->flags & PROCESS_FLAG_IO) {
         LinuxProcessTable_readIoFile(lp, procFd, scanMainThread);
      }

      if (ss->flags & PROCESS_FLAG_LINUX_NETIO) {
         LinuxProcessTable_readNetIO(lp, host);
      }

      #ifdef HAVE_DELAYACCT
      if (ss->flags & PROCESS_FLAG_LINUX_DELAYACCT) {
         LibNl_readDelayAcctData(this, lp);
      }
      #endif

      if (ss->flags & PROCESS_FLAG_LINUX_OOM) {
         LinuxProcessTable_readOomData(lp, procFd, mainTask);
      }

      if (ss->flags & PROCESS_FLAG_LINUX_IOPRIO) {
         LinuxProcess_updateIOPriority(proc);
      }

      if (ss->flags & PROCESS_FLAG_LINUX_SECATTR) {
         LinuxProcessTable_readSecattrData(lp, procFd, mainTask);
      }

      if (ss->flags & PROCESS_FLAG_CWD) {
         LinuxProcessTable_readCwd(lp, procFd, mainTask);
      }

      if ((ss->flags & PROCESS_FLAG_LINUX_AUTOGROUP) && this->haveAutogroup) {
         LinuxProcessTable_readAutogroup(lp, procFd, mainTask);
      }

      #ifdef SCHEDULER_SUPPORT
      if (ss->flags & PROCESS_FLAG_SCHEDPOL) {
         Scheduling_readProcessPolicy(proc);
      }
      #endif

      if (ss->flags & PROCESS_FLAG_LINUX_GPU || GPUMeter_active()) {
         if (mainTask) {
            lp->gpu_time = mainTask->gpu_time;
            lp->gpu_percent = mainTask->gpu_percent;
         } else {
            GPU_readProcessData(this, lp, procFd);
         }
      }

      /*
       * Final section after all data has been gathered
       */

      if (!proc->cmdline && statCommand[0] &&
          (proc->state == ZOMBIE || Process_isKernelThread(proc) || settings->showThreadNames)) {
         Process_updateCmdline(proc, statCommand, 0, strlen(statCommand));
      }

      if (!mainTask && proc->nlwp != 1) {
         // As the list of tasks/threads is presented as a flat view in procfs
         // below each directories main entry, it makes no sense to
         // look for further directories that will not be there.
         // For a single-threaded process, the task directory contains
         // only the main thread, which we skip above.
         // Done last so that the threads can copy the process-shared data
         // that has just been gathered for the main task.
         LinuxProcessTable_recurseProcTree(this, procFd, lhost, "task", lp);
      }

      proc->super.updated = true;
      Compat_openatArgClose(procFd);

      if (hideRunningInContainer && proc->isRunningInContainer == TRI_ON) {
         proc->super.show = false;
         continue;
      }

      if (Process_isKernelThread(proc)) {
         pt->kernelThreads++;
      } else if (Process_isUserlandThread(proc)) {
         pt->userlandThreads++;
      }

      /* Set at the end when we know if a new entry is a thread */
      proc->super.show = ! ((hideKernelThreads && Process_isKernelThread(proc)) || (hideUserlandThreads && Process_isUserlandThread(proc)));

      pt->totalTasks++;
      /* runningTasks is set in Machine_scanCPUTime() from /proc/stat */
      continue;

      // Exception handler.

errorReadingProcess:
      {
#ifdef HAVE_OPENAT
         if (procFd >= 0)
            close(procFd);
#endif

         if (preExisting) {
            /*
             * The only real reason for coming here (apart from Linux violating the /proc API)
             * would be the process going away with its /proc files disappearing (!HAVE_OPENAT).
             * However, we want to keep in the process list for now for the "highlight dying" mode.
             */
         } else {
            /* A really short-lived process that we don't have full info about */
            assert(ProcessTable_findProcess(pt, Process_getPid(proc)) == NULL);
            Process_delete((Object*)proc);
         }
      }
   }
   closedir(dir);
   return true;
}

static time_t LinuxProcessTable_eventStartTime(const LinuxMachine* lhost, uint64_t startBootNs) {
   return lhost->boottime + (time_t)(startBootNs / 1000000000ULL);
}

/* Whether the row describes the task that started at startBootNs */
static bool LinuxProcessTable_isStartedAt(const LinuxMachine* lhost, const Process* proc, uint64_t startBootNs) {
   const time_t started = LinuxProcessTable_eventStartTime(lhost, startBootNs);

   /* Both sides truncate to full seconds; allow for rounding at the edge */
   return proc->starttime_ctime >= started - 1 && proc->starttime_ctime <= started + 1;
}

/* Marks a row as gone, the same way Table_cleanupRow() does for rows that a
 * scan no longer finds: with highlighting it stays for the highlight time,
 * otherwise the tomb expires at once and the next cleanup removes the row. */
static void LinuxProcessTable_tombRow(const Machine* host, Process* proc) {
   const Settings* settings = host->settings;

   if (proc->super.tombStampMs > 0)
      return;

   /* Between scans host->monotonicMs still holds the time of the last scan,
    * while an event can arrive much later. Use a fresh timestamp for the
    * deadline without advancing the shared scan timestamp. */
   uint64_t nowMs;
   Platform_gettime_monotonic(&nowMs);

   proc->super.tombStampMs = nowMs;
   if (settings->highlightChanges)
      proc->super.tombStampMs += 1000 * (uint64_t)settings->highlightDelaySecs;
}

/* Takes over command line and program of the row a task was forked from */
static void LinuxProcessTable_copyCommand(Process* proc, const Process* from) {
   if (from->cmdline)
      Process_updateCmdline(proc, from->cmdline, from->cmdlineBasenameStart, from->cmdlineBasenameEnd);
   Process_updateExe(proc, from->procExe);
}

static void LinuxProcessTable_updateCommandFromExec(Process* proc, const ProcMonitorEvent* ev) {
   char filename[PROCMONITOR_FILENAME_LEN];
   String_safeStrncpy(filename, ev->filename, sizeof(filename));
   Process_updateExe(proc, filename[0] == '/' ? filename : NULL);

   const size_t argsLen = MINIMUM(ev->argsLen, sizeof(ev->args));
   if (argsLen) {
      char* command = xMalloc(argsLen + 1);
      memcpy(command, ev->args, argsLen);
      command[argsLen] = '\0';
      LinuxProcessTable_updateCmdlineFromBuffer(proc, command, (ssize_t)argsLen);
      free(command);
   } else {
      /* Like for zombies, the task name stands in for the command line */
      Process_updateCmdline(proc, proc->procComm, 0, proc->procComm ? strlen(proc->procComm) : 0);
   }
}

/*
 * A task started (fork, exec or new thread): it is added to the list the way
 * a scan of /proc would have found it, as far as the event tells. The
 * flag fromEvent makes the next scan read its command line in full.
 */
static void LinuxProcessTable_startTask(LinuxProcessTable* this, const ProcMonitorEvent* ev) {
   ProcessTable* pt = &this->super;
   Machine* host = pt->super.host;
   const LinuxMachine* lhost = (const LinuxMachine*) host;
   const Settings* settings = host->settings;

   const bool isThread = ev->type == PROCMONITOR_EVENT_THREAD_START;
   const bool isExec = ev->type == PROCMONITOR_EVENT_EXEC;
   const pid_t id = (pid_t) ev->tid;

   Process* proc = ProcessTable_findProcess(pt, id);
   const bool known = proc && proc->super.tombStampMs == 0 && LinuxProcessTable_isStartedAt(lhost, proc, ev->startBootNs);

   char comm[PROCMONITOR_COMM_LEN];
   String_safeStrncpy(comm, ev->comm, sizeof(comm));

   if (known) {
      /* A scan or an earlier event knows the task already; only an exec changes it */
      if (isExec) {
         LinuxProcess* lp = (LinuxProcess*) proc;
         Process_updateComm(proc, comm[0] ? comm : NULL);
         LinuxProcessTable_updateCommandFromExec(proc, ev);
         Process_makeCommandStr(proc, settings);
         lp->fromEvent = true;
      }
      return;
   }

   const bool reused = proc != NULL;
   if (!reused) {
      proc = LinuxProcess_new(host);
      Process_setPid(proc, id);
   } else {
      /* The PID now belongs to a new task: the row is taken over the way a
       * scan reuses it, resetting what the event cannot tell until the next
       * scan fills it in */
      proc->super.tombStampMs = 0;
      proc->super.seenStampMs = host->monotonicMs;
      proc->m_virt = 0;
      proc->m_resident = 0;
      proc->nlwp = 1;
      proc->minflt = 0;
      proc->majflt = 0;
   }

   LinuxProcess* lp = (LinuxProcess*) proc;

   Process_setThreadGroup(proc, (pid_t) ev->pid);
   Process_setParent(proc, (pid_t) ev->ppid);
   proc->isUserlandThread = isThread;
   lp->flags = ev->flags;
   proc->isKernelThread = (ev->flags & PF_KTHREAD) != 0;
   proc->state = UNKNOWN;
   lp->has_exit_status = false;

   proc->st_uid = ev->uid;
   proc->user = UsersTable_getRef(host->usersTable, ev->uid);

   proc->starttime_ctime = LinuxProcessTable_eventStartTime(lhost, ev->startBootNs);
   Process_fillStarttimeBuffer(proc);

   proc->time = 0;
   proc->percent_cpu = NAN;
   proc->percent_mem = 0.0;

   Process_updateComm(proc, comm[0] ? comm : NULL);
   if (isExec) {
      LinuxProcessTable_updateCommandFromExec(proc, ev);
   } else {
      /* A forked child runs its parent's program, a thread that of its process */
      const Process* from = ProcessTable_findProcess(pt, (pid_t)(isThread ? ev->pid : ev->ppid));
      if (from) {
         LinuxProcessTable_copyCommand(proc, from);
      } else {
         Process_updateExe(proc, NULL);
         Process_updateCmdline(proc, comm, 0, strlen(comm));
      }
   }
   lp->fromEvent = true;

   LinuxProcessTable_classifyContainerFromEvent(proc, id, ev->pidNsInum);

   proc->super.updated = true;
   proc->super.show = !(
      (settings->hideKernelThreads && Process_isKernelThread(proc)) ||
      (settings->hideUserlandThreads && Process_isUserlandThread(proc)) ||
      (settings->hideRunningInContainer && proc->isRunningInContainer == TRI_ON)
   );
   if (!reused)
      ProcessTable_add(pt, proc);

   Process_makeCommandStr(proc, settings);
}

/* A task ended: it is marked as gone with its exit status, adding it first
 * if it started and ended before it could be shown */
static void LinuxProcessTable_endTask(LinuxProcessTable* this, const ProcMonitorEvent* ev, pid_t id, bool groupTotals) {
   ProcessTable* pt = &this->super;
   Machine* host = pt->super.host;
   const LinuxMachine* lhost = (const LinuxMachine*) host;

   Process* proc = ProcessTable_findProcess(pt, id);
   if (proc && proc->super.tombStampMs > 0)
      return;

   /* For a process, the event comes from its last thread: compare the start
    * time only when it is the thread group leader */
   if (proc && (pid_t) ev->tid == id && !LinuxProcessTable_isStartedAt(lhost, proc, ev->startBootNs))
      return;

   if (!proc) {
      ProcMonitorEvent start = *ev;
      start.type = (id == (pid_t) ev->pid) ? PROCMONITOR_EVENT_FORK : PROCMONITOR_EVENT_THREAD_START;
      start.tid = (__u32) id;
      LinuxProcessTable_startTask(this, &start);
      proc = ProcessTable_findProcess(pt, id);
      if (!proc)
         return;
   }

   LinuxProcess* lp = (LinuxProcess*) proc;
   proc->state = DEFUNCT;
   lp->exit_status = ev->exitCode;
   lp->has_exit_status = true;

   /* The final CPU time; a row that never saw a scan gets its CPU usage
    * over the current interval, as all of it was consumed in there */
   if (groupTotals || (pid_t) ev->tid == id) {
      proc->time = MAXIMUM(proc->time, ev->cpuNs / 10000000ULL);
      if (isnan(proc->percent_cpu) && lhost->period > 0.0) {
         float percent_cpu = proc->time / lhost->period * 100.0;
         proc->percent_cpu = MINIMUM(percent_cpu, host->activeCPUs * 100.0F);
         Process_updateCPUFieldWidths(proc->percent_cpu);
      }
   }

   LinuxProcessTable_tombRow(host, proc);
}

static void LinuxProcessTable_applyProcEvent(const ProcMonitorEvent* ev, void* ctx) {
   LinuxProcessTable* this = ctx;

   switch (ev->type) {
      case PROCMONITOR_EVENT_FORK:
      case PROCMONITOR_EVENT_EXEC:
      case PROCMONITOR_EVENT_THREAD_START:
         LinuxProcessTable_startTask(this, ev);
         break;
      case PROCMONITOR_EVENT_EXIT:
         /* Reported by the last thread; if that is not the leader, its own row ends too */
         if (ev->tid != ev->pid)
            LinuxProcessTable_endTask(this, ev, (pid_t) ev->tid, false);
         LinuxProcessTable_endTask(this, ev, (pid_t) ev->pid, true);
         break;
      case PROCMONITOR_EVENT_THREAD_EXIT:
         LinuxProcessTable_endTask(this, ev, (pid_t) ev->tid, false);
         break;
      default:
         break;
   }
}

/* Machine.wakeupHandler: applies the pending process events between scans */
static bool LinuxProcessTable_handleWakeup(Machine* host) {
   LinuxProcessTable* this = (LinuxProcessTable*) host->processTable;
   return ProcMonitor_consume(LinuxProcessTable_applyProcEvent, this) > 0;
}

void ProcessTable_goThroughEntries(ProcessTable* super) {
   LinuxProcessTable* this = (LinuxProcessTable*) super;
   Machine* host = super->super.host;
   const Settings* settings = host->settings;
   LinuxMachine* lhost = (LinuxMachine*) host;

   if (settings->ss->flags & PROCESS_FLAG_LINUX_AUTOGROUP) {
      // Refer to sched(7) 'autogroup feature' section
      // The kernel feature can be enabled/disabled through procfs at
      // any time, so check for it at the start of each sample - only
      // read from per-process procfs files if it's globally enabled.
      this->haveAutogroup = LinuxProcess_isAutogroupEnabled();
   } else {
      this->haveAutogroup = false;
   }

   if (settings->ss->flags & PROCESS_FLAG_LINUX_NETIO) {
      /* Only load/refresh the network data when a NET rate column is shown. */
      NetMonitor_update();
      if (!NetMonitor_isActive())
         NetLinkNet_update();
   }

#ifdef HAVE_EBPF_PROCMON
   ProcMonitor_update(settings->ebpfProcessEvents, !settings->hideUserlandThreads);
#endif

   /* Shift GPU values */
   {
      lhost->prevGpuTime = lhost->curGpuTime;
      lhost->curGpuTime = 0;

      for (GPUEngineData* engine = lhost->gpuEngineData; engine; engine = engine->next) {
         engine->prevTime = engine->curTime;
         engine->curTime = 0;
      }
   }

   /* PROCDIR is an absolute path */
   assert(PROCDIR[0] == '/');
#ifdef HAVE_OPENAT
   openat_arg_t rootFd = AT_FDCWD;
#else
   openat_arg_t rootFd = "";
#endif

   LinuxProcessTable_recurseProcTree(this, rootFd, lhost, PROCDIR, NULL);

   /* Events that arrived during the walk through /proc are applied right
    * after it; later ones as soon as they come in, see Machine.wakeupFd */
   ProcMonitor_consume(LinuxProcessTable_applyProcEvent, this);
   host->wakeupFd = ProcMonitor_wakeupFd();
   host->wakeupHandler = host->wakeupFd >= 0 ? LinuxProcessTable_handleWakeup : NULL;
}
