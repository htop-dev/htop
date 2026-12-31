/*
htop - LinuxMachine.c
(C) 2014 Hisham H. Muhammad
Released under the GNU GPLv2+, see the COPYING file
in the source distribution for its full text.
*/

#include "config.h" // IWYU pragma: keep

#include "linux/LinuxMachine.h"

#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <time.h>

#include "CRT.h"
#include "Macros.h"
#include "ProcessTable.h"
#include "Row.h"
#include "Settings.h"
#include "UsersTable.h"

#include "linux/Compat.h"
#include "linux/Platform.h" // needed for GNU/hurd to get PATH_MAX  // IWYU pragma: keep

#ifdef HAVE_SENSORS_SENSORS_H
#include "LibSensors.h"
#endif

#ifndef O_PATH
#define O_PATH         010000000 // declare for ancient glibc versions
#endif

/* Similar to get_nprocs_conf(3) / _SC_NPROCESSORS_CONF
 * https://sourceware.org/git/?p=glibc.git;a=blob;f=sysdeps/unix/sysv/linux/getsysstats.c;hb=HEAD
 */
static void LinuxMachine_updateCPUcount(LinuxMachine* this) {
   unsigned int existing = 0, active = 0;
   Machine* super = &this->super;

   // Initialize the cpuData array before anything else.
   if (!this->cpuData) {
      this->cpuData = xCalloc(2, sizeof(CPUData));
      this->cpuData[0].online = true; /* average is always "online" */
      this->cpuData[1].online = true;
      super->activeCPUs = 1;
      super->existingCPUs = 1;
   }

   DIR* dir = opendir("/sys/devices/system/cpu");
   if (!dir)
      return;

   unsigned int currExisting = super->existingCPUs;
   unsigned int maxSeen = 0;

   const struct dirent* entry;
   while ((entry = readdir(dir)) != NULL) {
      if (entry->d_type != DT_DIR && entry->d_type != DT_UNKNOWN)
         continue;

      if (!String_startsWith(entry->d_name, "cpu"))
         continue;

      char* endp;
      unsigned long int sysid = strtoul(entry->d_name + 3, &endp, 10);
      if (sysid >= UINT_MAX || endp == entry->d_name + 3 || *endp != '\0')
         continue;
      unsigned int cpuid = (unsigned int)sysid + 1;

#ifdef HAVE_OPENAT
      int cpuDirFd = openat(xDirfd(dir), entry->d_name, O_DIRECTORY | O_PATH | O_NOFOLLOW);
      if (cpuDirFd < 0)
         continue;
#else
      char cpuDirFd[4096];
      xSnprintf(cpuDirFd, sizeof(cpuDirFd), "/sys/devices/system/cpu/%s", entry->d_name);
#endif

      existing++;

      /* The scan only writes `online` for CPUs it actually finds, so a CPU
       * unplugged from the middle of the range would keep its last value for
       * the rest of the session: the count cannot shrink (the array still has
       * to reach the highest id) and nothing else ever clears the flag.
       * Clear them once, then let the rest of this scan turn back on whatever
       * is still there. This sits on the first CPU we count rather than before
       * the loop so that the "no CPU found" case below still leaves the
       * previous state alone, instead of marking every CPU offline. */
      if (existing == 1) {
         for (unsigned int i = 1; i <= currExisting; i++)
            this->cpuData[i].online = false;
      }

      /* readdir() iterates with no specific order */
      unsigned int max = MAXIMUM(existing, cpuid);
      maxSeen = MAXIMUM(maxSeen, max);
      if (max > currExisting) {
         this->cpuData = xReallocArrayZero(this->cpuData, currExisting ? (currExisting + 1) : 0, max + /* aggregate */ 1, sizeof(CPUData));
         this->cpuData[0].online = true; /* average is always "online" */
         currExisting = max;
      }

      char buffer[8];
      ssize_t res = Compat_readfileat(cpuDirFd, "online", buffer, sizeof(buffer));
      /* If the file "online" does not exist or on failure count as active */
      if (res < 1 || buffer[0] != '0') {
         active++;
         this->cpuData[cpuid].online = true;
      } else {
         this->cpuData[cpuid].online = false;
      }

      Compat_openatArgClose(cpuDirFd);
   }

   closedir(dir);

   // return if no CPU is found
   if (existing < 1)
      return;

   /* The array is only ever grown inside the loop, because readdir() gives no
    * ordering guarantee and a CPU may still show up later in the same scan.
    * Shrinking therefore has to wait until every entry has been seen. Without
    * this, a hot-unplugged CPU is never released: existingCPUs keeps the old
    * value forever, so htop goes on drawing a meter for a CPU that is gone. */
   if (maxSeen < currExisting) {
      this->cpuData = xReallocArrayZero(this->cpuData, currExisting + 1, maxSeen + /* aggregate */ 1, sizeof(CPUData));
      currExisting = maxSeen;
   }

#ifdef HAVE_SENSORS_SENSORS_H
   /* When started with offline CPUs, libsensors does not monitor those,
    * even when they become online. */
   if (super->existingCPUs != 0 && (active > super->activeCPUs || currExisting > super->existingCPUs))
      LibSensors_reload();
#endif

   super->activeCPUs = active;
   assert(existing <= currExisting);
   super->existingCPUs = currExisting;
}

/* Sets types[cpu + 1] to coreType for every CPU in a sysfs CPU list file
   (e.g. "0-7,16-23"). Returns the number of CPUs set. */
static unsigned int LinuxMachine_readCPUListCoreType(const char* path, CPUCoreType* types, unsigned int existingCPUs, CPUCoreType coreType) {
   char buffer[4096];
   ssize_t res = Compat_readfile(path, buffer, sizeof(buffer));
   /* A list that fills the buffer may have been cut off in the middle of a number */
   if (res < 1 || (size_t)res >= sizeof(buffer) - 1)
      return 0;

   unsigned int count = 0;
   const char* p = buffer;
   for (;;) {
      char* end;
      unsigned long first = strtoul(p, &end, 10);
      if (end == p)
         break;

      unsigned long last = first;
      if (*end == '-') {
         p = end + 1;
         last = strtoul(p, &end, 10);
         if (end == p || last < first)
            break;
      }

      for (unsigned long cpu = first; cpu <= last && cpu < existingCPUs; cpu++) {
         types[cpu + 1] = coreType;
         count++;
      }

      if (*end != ',')
         break;

      p = end + 1;
   }

   return count;
}

static bool LinuxMachine_fetchCPUCoreTypesFromPMU(LinuxMachine* this) {
   /* Hybrid Intel CPUs register one perf PMU per core type, each listing
      its online CPUs: cpu_core for P-cores, cpu_atom for E-cores and
      cpu_lowpower for the low power E-cores. */
   const unsigned int existingCPUs = this->super.existingCPUs;
   CPUCoreType *types = xCalloc(existingCPUs + 1, sizeof(CPUCoreType));
   for (unsigned int i = 0; i <= existingCPUs; i++)
      types[i] = CPU_CORE_TYPE_UNKNOWN;

   unsigned int performance = LinuxMachine_readCPUListCoreType("/sys/devices/cpu_core/cpus", types, existingCPUs, CPU_CORE_TYPE_PERFORMANCE);
   unsigned int efficiency = LinuxMachine_readCPUListCoreType("/sys/devices/cpu_atom/cpus", types, existingCPUs, CPU_CORE_TYPE_EFFICIENCY);
   efficiency += LinuxMachine_readCPUListCoreType("/sys/devices/cpu_lowpower/cpus", types, existingCPUs, CPU_CORE_TYPE_EFFICIENCY);

   /* Only lists showing both kinds of core are used. As offline CPUs are
      left out of them, a CPU not listed keeps the type found before, e.g.
      while all E-cores are offline. */
   if (performance == 0 || efficiency == 0) {
      free(types);
      return false;
   }

   for (unsigned int i = 1; i <= existingCPUs; i++)
      if (types[i] != CPU_CORE_TYPE_UNKNOWN)
         this->cpuData[i].coreType = types[i];

   free(types);
   return true;
}

static bool LinuxMachine_readCPUCapacity(unsigned int cpu, unsigned long* capacity) {
   char path[64];
   xSnprintf(path, sizeof(path), "/sys/devices/system/cpu/cpu%u/cpu_capacity", cpu);

   char buffer[16];
   if (Compat_readfile(path, buffer, sizeof(buffer)) < 1)
      return false;

   char* end;
   *capacity = strtoul(buffer, &end, 10);
   return end != buffer;
}

static void LinuxMachine_fetchCPUCoreTypesFromCapacity(LinuxMachine* this) {
   /* On ARM and RISC-V, cpu_capacity gives the relative performance of each
      CPU, 1024 for the fastest. The CPUs with the lowest capacity are the
      little cores of a big.LITTLE (or DynamIQ) system. */
   const unsigned int existingCPUs = this->super.existingCPUs;
   unsigned long* capacities = xCalloc(existingCPUs, sizeof(unsigned long));
   unsigned long minCapacity = ULONG_MAX;
   unsigned long maxCapacity = 0;

   for (unsigned int cpu = 0; cpu < existingCPUs; cpu++) {
      unsigned long capacity;
      if (!LinuxMachine_readCPUCapacity(cpu, &capacity)) {
         /* Offline CPUs may lack cpu_capacity. Keep the previous types unless
            the missing capacity is just a gap in the CPU ID range. */
         char path[64];
         xSnprintf(path, sizeof(path), "/sys/devices/system/cpu/cpu%u", cpu);
         if (this->cpuData[cpu + 1].online || access(path, F_OK) == 0 || errno != ENOENT) {
            free(capacities);
            return;
         }

         capacities[cpu] = ULONG_MAX;
         continue;
      }

      capacities[cpu] = capacity;
      minCapacity = MINIMUM(minCapacity, capacity);
      maxCapacity = MAXIMUM(maxCapacity, capacity);
   }

   if (minCapacity < maxCapacity) {
      for (unsigned int cpu = 0; cpu < existingCPUs; cpu++) {
         if (capacities[cpu] == ULONG_MAX)
            continue;

         this->cpuData[cpu + 1].coreType = capacities[cpu] == minCapacity ? CPU_CORE_TYPE_EFFICIENCY : CPU_CORE_TYPE_PERFORMANCE;
      }
   }

   free(capacities);
}

static void LinuxMachine_fetchCPUCoreTypes(LinuxMachine* this) {
   if (!LinuxMachine_fetchCPUCoreTypesFromPMU(this))
      LinuxMachine_fetchCPUCoreTypesFromCapacity(this);

   /* Remember which CPUs were online, as offline ones may have been missed */
   const unsigned int existingCPUs = this->super.existingCPUs;
   this->typeFetchOnline = xReallocArray(this->typeFetchOnline, existingCPUs + 1, sizeof(bool));
   this->typeFetchCPUs = existingCPUs;

   for (unsigned int i = 1; i <= existingCPUs; i++)
      this->typeFetchOnline[i] = this->cpuData[i].online;
}

/* Whether CPUs were added or removed, or came online or went offline, since
   the core types were fetched */
static bool LinuxMachine_haveCPUsChangedSinceTypeFetch(const LinuxMachine* this) {
   const unsigned int existingCPUs = this->super.existingCPUs;
   if (existingCPUs != this->typeFetchCPUs)
      return true;

   for (unsigned int i = 1; i <= existingCPUs; i++)
      if (this->cpuData[i].online != this->typeFetchOnline[i])
         return true;

   return false;
}

static void LinuxMachine_scanMemoryInfo(LinuxMachine* this) {
   Machine* host = &this->super;
   memory_t availableMem = 0;
   memory_t freeMem = 0;
   memory_t totalMem = 0;
   memory_t buffersMem = 0;
   memory_t cachedMem = 0;
   memory_t sharedMem = 0;
   memory_t swapTotalMem = 0;
   memory_t swapCacheMem = 0;
   memory_t swapFreeMem = 0;
   memory_t sreclaimableMem = 0;
   memory_t zswapCompMem = 0;
   memory_t zswapOrigMem = 0;
   bool zswapCompAvailable = false;
   bool zswapOrigAvailable = false;

   FILE* file = fopen(PROCMEMINFOFILE, "r");
   if (!file)
      CRT_fatalError("Cannot open " PROCMEMINFOFILE);

   char buffer[128];
   while (fgets(buffer, sizeof(buffer), file)) {

      #define tryRead(label, variable)                                       \
         if (String_startsWith(buffer, label)) {                             \
            memory_t parsed_;                                                \
            if (sscanf(buffer + strlen(label), "%llu kB", &parsed_) == 1) {  \
               (variable) = parsed_;                                         \
            }                                                                \
            break;                                                           \
         } else (void) 0 /* Require a ";" after the macro use. */
      #define tryReadFlag(label, variable, flag)                             \
         if (String_startsWith(buffer, label)) {                             \
            memory_t parsed_;                                                \
            (flag) = sscanf(buffer + strlen(label), "%llu kB", &parsed_) == 1; \
            if (flag) {                                                       \
               (variable) = parsed_;                                         \
            }                                                                \
            break;                                                           \
         } else (void) 0 /* Require a ";" after the macro use. */

      switch (buffer[0]) {
         case 'M':
            tryRead("MemAvailable:", availableMem);
            tryRead("MemFree:", freeMem);
            tryRead("MemTotal:", totalMem);
            break;
         case 'B':
            tryRead("Buffers:", buffersMem);
            break;
         case 'C':
            tryRead("Cached:", cachedMem);
            break;
         case 'S':
            switch (buffer[1]) {
               case 'h':
                  tryRead("Shmem:", sharedMem);
                  break;
               case 'w':
                  tryRead("SwapTotal:", swapTotalMem);
                  tryRead("SwapCached:", swapCacheMem);
                  tryRead("SwapFree:", swapFreeMem);
                  break;
               case 'R':
                  tryRead("SReclaimable:", sreclaimableMem);
                  break;
            }
            break;
         case 'Z':
            tryReadFlag("Zswap:", zswapCompMem, zswapCompAvailable);
            tryReadFlag("Zswapped:", zswapOrigMem, zswapOrigAvailable);
            break;
      }

      #undef tryReadFlag
      #undef tryRead
   }

   fclose(file);

   /*
    * Compute memory partition like procps(free)
    *  https://gitlab.com/procps-ng/procps/-/blob/master/proc/sysinfo.c
    *
    * Adjustments:
    *  - Shmem in part of Cached (see https://lore.kernel.org/patchwork/patch/648763/),
    *    do not show twice by subtracting from Cached and do not subtract twice from used.
    */
   host->totalMem = totalMem;
   this->cachedMem = cachedMem + sreclaimableMem - sharedMem;
   this->sharedMem = sharedMem;
   const memory_t usedDiff = freeMem + cachedMem + sreclaimableMem + buffersMem;
   this->usedMem = (totalMem >= usedDiff) ? totalMem - usedDiff : totalMem - freeMem;
   this->buffersMem = buffersMem;
   this->availableMem = availableMem != 0 ? MINIMUM(availableMem, totalMem) : freeMem;
   host->totalSwap = swapTotalMem;
   host->usedSwap = swapTotalMem - swapFreeMem - swapCacheMem;
   host->cachedSwap = swapCacheMem;
   this->zswap.available = zswapCompAvailable && zswapOrigAvailable;
   this->zswap.usedZswapComp = zswapCompMem;
   this->zswap.usedZswapOrig = zswapOrigMem;
}

static void LinuxMachine_scanZswapInfo(LinuxMachine* this) {
   ZswapStats* zswap = &this->zswap;

   zswap->enabled = false;
   zswap->hasPoolLimit = false;
   zswap->totalZswapPool = 0;

   if (!zswap->available)
      return;

   /* If the parameter is unavailable, counters from /proc/meminfo imply enabled. */
   char buffer[16];
   ssize_t enabledRead = Compat_readfile("/sys/module/zswap/parameters/enabled", buffer, sizeof(buffer));
   zswap->enabled = enabledRead <= 0 || (buffer[0] != 'N' && buffer[0] != 'n');

   if (!zswap->enabled)
      return;

   ssize_t limitRead = Compat_readfile("/sys/module/zswap/parameters/max_pool_percent", buffer, sizeof(buffer));
   unsigned int maxPoolPercent;
   if (limitRead > 0 && sscanf(buffer, "%u", &maxPoolPercent) == 1 && maxPoolPercent <= 100) {
      zswap->hasPoolLimit = true;
      zswap->totalZswapPool = this->super.totalMem * maxPoolPercent / 100;
   }
}

static void LinuxMachine_scanHugePages(LinuxMachine* this) {
   this->totalHugePageMem = 0;
   for (size_t i = 0; i < HTOP_HUGEPAGE_COUNT; i++) {
      this->usedHugePageMem[i] = MEMORY_MAX;
   }

   DIR* dir = opendir("/sys/kernel/mm/hugepages");
   if (!dir)
      return;

   const struct dirent* entry;
   while ((entry = readdir(dir)) != NULL) {
      const char* name = entry->d_name;

      /* Ignore all non-directories */
      if (entry->d_type != DT_DIR && entry->d_type != DT_UNKNOWN)
         continue;

      if (!String_startsWith(name, "hugepages-"))
         continue;

      char* endptr;
      unsigned long int hugePageSize = strtoul(name + strlen("hugepages-"), &endptr, 10);
      if (!endptr || *endptr != 'k')
         continue;

      char content[64];
      char hugePagePath[128];
      ssize_t r;

      xSnprintf(hugePagePath, sizeof(hugePagePath), "/sys/kernel/mm/hugepages/%s/nr_hugepages", name);
      r = Compat_readfile(hugePagePath, content, sizeof(content));
      if (r <= 0)
         continue;

      memory_t total = strtoull(content, NULL, 10);
      if (total == 0)
         continue;

      xSnprintf(hugePagePath, sizeof(hugePagePath), "/sys/kernel/mm/hugepages/%s/free_hugepages", name);
      r = Compat_readfile(hugePagePath, content, sizeof(content));
      if (r <= 0)
         continue;

      memory_t free = strtoull(content, NULL, 10);

      int shift = ffsl(hugePageSize) - 1 - (HTOP_HUGEPAGE_BASE_SHIFT - 10);
      assert(shift >= 0 && shift < HTOP_HUGEPAGE_COUNT);

      this->totalHugePageMem += total * hugePageSize;
      this->usedHugePageMem[shift] = (total - free) * hugePageSize;
   }

   closedir(dir);
}

static bool LinuxMachine_isZramBlockName(const char* name) {
   if (!String_startsWith(name, "zram"))
      return false;

   name += strlen("zram");
   if (*name == '\0')
      return false;

   for (; *name != '\0'; name++) {
      if (*name < '0' || *name > '9')
         return false;
   }

   return true;
}

static void LinuxMachine_scanZramDevice(openat_arg_t blockDirFd, const char* name, memory_t* totalZram, memory_t* usedZramComp, memory_t* usedZramOrig) {
#ifdef HAVE_OPENAT
   int zramDirFd = Compat_openat(blockDirFd, name, O_DIRECTORY | O_PATH);
   if (zramDirFd < 0)
      return;
#else
   char zramDirFd[4096];
   xSnprintf(zramDirFd, sizeof(zramDirFd), "%s/%s", blockDirFd, name);
#endif

   memory_t size = 0;
   memory_t orig_data_size = 0;
   memory_t compr_data_size = 0;
   char disksize[64];
   char mm_stat[256];

   ssize_t disksizeRead = Compat_readfileat(zramDirFd, "disksize", disksize, sizeof(disksize));
   ssize_t mmStatRead = Compat_readfileat(zramDirFd, "mm_stat", mm_stat, sizeof(mm_stat));

   if (disksizeRead > 0 && mmStatRead > 0 &&
       1 == sscanf(disksize, "%llu", &size) &&
       2 == sscanf(mm_stat, "%llu %llu", &orig_data_size, &compr_data_size)) {
      *totalZram += size;
      *usedZramComp += compr_data_size;
      *usedZramOrig += orig_data_size;
   }

   Compat_openatArgClose(zramDirFd);
}

static void LinuxMachine_scanZramInfo(LinuxMachine* this) {
   memory_t totalZram = 0;
   memory_t usedZramComp = 0;
   memory_t usedZramOrig = 0;

   DIR* dir = opendir("/sys/block");
   if (dir) {
#ifdef HAVE_OPENAT
      openat_arg_t blockDirFd = xDirfd(dir);
#else
      openat_arg_t blockDirFd = "/sys/block";
#endif
      const struct dirent* entry;
      while ((entry = readdir(dir)) != NULL) {
         /* zram devices are named zramN; enumerate existing sysfs entries
          * instead of probing zram0, zram1, ... until an absent device. */
         if (!LinuxMachine_isZramBlockName(entry->d_name))
            continue;

         LinuxMachine_scanZramDevice(blockDirFd, entry->d_name, &totalZram, &usedZramComp, &usedZramOrig);
      }

      closedir(dir);
   }

   this->zram.totalZram = totalZram / 1024;
   this->zram.usedZramComp = usedZramComp / 1024;
   this->zram.usedZramOrig = usedZramOrig / 1024;
   if (this->zram.usedZramComp > this->zram.usedZramOrig) {
      this->zram.usedZramComp = this->zram.usedZramOrig;
   }
}

static void LinuxMachine_scanZfsArcstats(LinuxMachine* this) {
   memory_t dbufSize = 0;
   memory_t dnodeSize = 0;
   memory_t bonusSize = 0;

   FILE* file = fopen(PROCARCSTATSFILE, "r");
   if (file == NULL) {
      this->zfs.enabled = 0;
      return;
   }
   char buffer[128];
   while (fgets(buffer, 128, file)) {
      #define tryRead(label, variable)                                         \
         if (String_startsWith(buffer, label)) {                               \
            sscanf(buffer + strlen(label), " %*2u %32llu", variable);          \
            break;                                                             \
         } else (void) 0 /* Require a ";" after the macro use. */
      #define tryReadFlag(label, variable, flag)                                      \
         if (String_startsWith(buffer, label)) {                                      \
            (flag) = (1 == sscanf(buffer + strlen(label), " %*2u %32llu", variable)); \
            break;                                                                    \
         } else (void) 0 /* Require a ";" after the macro use. */

      switch (buffer[0]) {
         case 'c':
            tryRead("c_min", &this->zfs.min);
            tryRead("c_max", &this->zfs.max);
            tryReadFlag("compressed_size", &this->zfs.compressed, this->zfs.isCompressed);
            break;
         case 'u':
            tryRead("uncompressed_size", &this->zfs.uncompressed);
            break;
         case 's':
            tryRead("size", &this->zfs.size);
            break;
         case 'h':
            tryRead("hdr_size", &this->zfs.header);
            break;
         case 'd':
            tryRead("dbuf_size", &dbufSize);
            tryRead("dnode_size", &dnodeSize);
            break;
         case 'b':
            tryRead("bonus_size", &bonusSize);
            break;
         case 'a':
            tryRead("anon_size", &this->zfs.anon);
            break;
         case 'm':
            tryRead("mfu_size", &this->zfs.MFU);
            tryRead("mru_size", &this->zfs.MRU);
            break;
      }

      #undef tryRead
      #undef tryReadFlag
   }
   fclose(file);

   this->zfs.enabled = (this->zfs.size > 0 ? 1 : 0);
   this->zfs.size   /= 1024;
   this->zfs.min    /= 1024;
   this->zfs.max    /= 1024;
   this->zfs.MFU    /= 1024;
   this->zfs.MRU    /= 1024;
   this->zfs.anon   /= 1024;
   this->zfs.header /= 1024;
   this->zfs.other   = (dbufSize + dnodeSize + bonusSize) / 1024;
   if ( this->zfs.isCompressed ) {
      this->zfs.compressed /= 1024;
      this->zfs.uncompressed /= 1024;
   }
}

static void LinuxMachine_scanCPUTime(LinuxMachine* this) {
   Machine* super = &this->super;

   LinuxMachine_updateCPUcount(this);

   // CPUs added or brought online since the core types were fetched may not have a type yet
   if (LinuxMachine_haveCPUsChangedSinceTypeFetch(this))
      LinuxMachine_fetchCPUCoreTypes(this);

   FILE* file = fopen(PROCSTATFILE, "r");
   if (!file)
      CRT_fatalError("Cannot open " PROCSTATFILE);

   // One thread per CPU thread + one for the average
   assert(super->existingCPUs < UINT_MAX - 1);
   bool adjCpuIdProcessed[super->existingCPUs + 1];
   memset(adjCpuIdProcessed, 0, sizeof(adjCpuIdProcessed));

   for (unsigned int i = 0; i <= super->existingCPUs; i++) {
      char buffer[PROC_LINE_LENGTH + 1];
      unsigned long long int usertime, nicetime, systemtime, idletime;
      unsigned long long int ioWait = 0, irq = 0, softIrq = 0, steal = 0, guest = 0, guestnice = 0;

      const char* ok = fgets(buffer, sizeof(buffer), file);
      if (!ok)
         break;

      // cpu fields are sorted first
      if (!String_startsWith(buffer, "cpu"))
         break;

      // Depending on your kernel version,
      // 5, 7, 8 or 9 of these fields will be set.
      // The rest will remain at zero.
      unsigned int adjCpuId;
      if (i == 0) {
         (void) sscanf(buffer, "cpu  %16llu %16llu %16llu %16llu %16llu %16llu %16llu %16llu %16llu %16llu", &usertime, &nicetime, &systemtime, &idletime, &ioWait, &irq, &softIrq, &steal, &guest, &guestnice);
         adjCpuId = 0;
      } else {
         unsigned int cpuid;
         (void) sscanf(buffer, "cpu%4u %16llu %16llu %16llu %16llu %16llu %16llu %16llu %16llu %16llu %16llu", &cpuid, &usertime, &nicetime, &systemtime, &idletime, &ioWait, &irq, &softIrq, &steal, &guest, &guestnice);
         if (cpuid >= super->existingCPUs)
            break;
         adjCpuId = cpuid + 1;
      }

      if (adjCpuId > super->existingCPUs)
         break;

      // Guest time is already accounted in usertime
      usertime -= guest;
      nicetime -= guestnice;
      // Fields existing on kernels >= 2.6
      // (and RHEL's patched kernel 2.4...)
      unsigned long long int idlealltime = idletime + ioWait;
      unsigned long long int systemalltime = systemtime + irq + softIrq;
      unsigned long long int virtalltime = guest + guestnice;
      unsigned long long int totaltime = usertime + nicetime + systemalltime + idlealltime + steal + virtalltime;
      CPUData* cpuData = &(this->cpuData[adjCpuId]);
      // Since we do a subtraction (usertime - guest) and cputime64_to_clock_t()
      // used in /proc/stat rounds down numbers, it can lead to a case where the
      // integer overflow.
      cpuData->userPeriod = saturatingSub(usertime, cpuData->userTime);
      cpuData->nicePeriod = saturatingSub(nicetime, cpuData->niceTime);
      cpuData->systemPeriod = saturatingSub(systemtime, cpuData->systemTime);
      cpuData->systemAllPeriod = saturatingSub(systemalltime, cpuData->systemAllTime);
      cpuData->idleAllPeriod = saturatingSub(idlealltime, cpuData->idleAllTime);
      cpuData->idlePeriod = saturatingSub(idletime, cpuData->idleTime);
      cpuData->ioWaitPeriod = saturatingSub(ioWait, cpuData->ioWaitTime);
      cpuData->irqPeriod = saturatingSub(irq, cpuData->irqTime);
      cpuData->softIrqPeriod = saturatingSub(softIrq, cpuData->softIrqTime);
      cpuData->stealPeriod = saturatingSub(steal, cpuData->stealTime);
      cpuData->guestPeriod = saturatingSub(virtalltime, cpuData->guestTime);
      cpuData->totalPeriod = saturatingSub(totaltime, cpuData->totalTime);
      cpuData->userTime = usertime;
      cpuData->niceTime = nicetime;
      cpuData->systemTime = systemtime;
      cpuData->systemAllTime = systemalltime;
      cpuData->idleAllTime = idlealltime;
      cpuData->idleTime = idletime;
      cpuData->ioWaitTime = ioWait;
      cpuData->irqTime = irq;
      cpuData->softIrqTime = softIrq;
      cpuData->stealTime = steal;
      cpuData->guestTime = virtalltime;
      cpuData->totalTime = totaltime;

      adjCpuIdProcessed[adjCpuId] = true;
   }

   for (unsigned int i = 0; i <= super->existingCPUs; i++) {
      if (!adjCpuIdProcessed[i]) {
         // Skipped an ID, but /proc/stat is ordered => threads in between are offline
         // Keep the core type: it does not change, and an offline CPU may not be listed again
         CPUCoreType coreType = this->cpuData[i].coreType;
         this->cpuData[i] = (CPUData){ .coreType = coreType, };
      }
   }

   /* The processes are not scanned while the list is paused, so add up the time until then */
   if (super->processesScanned) {
      this->period = 0.0;
      super->processesScanned = false;
   }
   this->period += (double)this->cpuData[0].totalPeriod / super->activeCPUs;

   if (!ferror(file) && !feof(file)) {
      char buffer[PROC_LINE_LENGTH + 1];
      while (fgets(buffer, sizeof(buffer), file)) {
         if (String_startsWith(buffer, "procs_running")) {
            this->runningTasks = (unsigned int) strtoul(buffer + strlen("procs_running"), NULL, 10);
            break;
         }
      }
   }

   fclose(file);
}

static int scanCPUFrequencyFromSysCPUFreq(LinuxMachine* this) {
   const Machine* super = &this->super;
   int numCPUsWithFrequency = 0;
   unsigned long totalFrequency = 0;

   /*
    * On some AMD and Intel CPUs read()ing scaling_cur_freq is quite slow (> 1ms). This delay
    * accumulates for every core. For details see issue#471.
    * If the read on CPU 0 takes longer than 500us bail out and fall back to reading the
    * frequencies from /proc/cpuinfo.
    * Once the condition has been met, bail out early for the next couple of scans.
    */
   static int timeout = 0;

   if (timeout > 0) {
      timeout--;
      return -1;
   }

   for (unsigned int i = 0; i < super->existingCPUs; ++i) {
      if (!Machine_isCPUonline(super, i))
         continue;

      char pathBuffer[64];
      xSnprintf(pathBuffer, sizeof(pathBuffer), "/sys/devices/system/cpu/cpu%u/cpufreq/scaling_cur_freq", i);

      struct timespec start;
      if (i == 0)
         clock_gettime(CLOCK_MONOTONIC, &start);

      FILE* file = fopen(pathBuffer, "r");
      if (!file)
         return -errno;

      unsigned long frequency;
      if (fscanf(file, "%lu", &frequency) == 1) {
         /* convert kHz to MHz */
         frequency = frequency / 1000;
         this->cpuData[i + 1].frequency = frequency;
         numCPUsWithFrequency++;
         totalFrequency += frequency;
      }

      fclose(file);

      if (i == 0) {
         struct timespec end;
         clock_gettime(CLOCK_MONOTONIC, &end);
         const time_t timeTakenUs = (end.tv_sec - start.tv_sec) * 1000000 + (end.tv_nsec - start.tv_nsec) / 1000;
         if (timeTakenUs > 500) {
            timeout = 30;
            return -1;
         }
      }
   }

   if (numCPUsWithFrequency > 0)
      this->cpuData[0].frequency = (double)totalFrequency / numCPUsWithFrequency;

   return 0;
}

static void scanCPUFrequencyFromCPUinfo(LinuxMachine* this) {
   const Machine* super = &this->super;

   FILE* file = fopen(PROCCPUINFOFILE, "r");
   if (file == NULL)
      return;

   int numCPUsWithFrequency = 0;
   double totalFrequency = 0;
   int cpuid = -1;

   while (!feof(file)) {
      double frequency;
      char buffer[PROC_LINE_LENGTH];

      if (fgets(buffer, PROC_LINE_LENGTH, file) == NULL)
         break;

      if (
         (sscanf(buffer, "processor : %d", &cpuid) == 1) ||
         (sscanf(buffer, "cpu number : %d", &cpuid) == 1) // s390: https://github.com/torvalds/linux/blob/v6.15/arch/s390/kernel/processor.c#L349
      ) {
         continue;
      } else if (
         (sscanf(buffer, "cpu MHz : %lf", &frequency) == 1) ||
         (sscanf(buffer, "CPU MHz : %lf", &frequency) == 1) || // LooooongArch: https://github.com/torvalds/linux/blob/v6.15/arch/loongarch/kernel/proc.c#L42
         (sscanf(buffer, "cpu MHz dynamic : %lf", &frequency) == 1) || // s390: https://github.com/torvalds/linux/blob/v6.15/arch/s390/kernel/processor.c#L335
         (sscanf(buffer, "clock : %lfMHz", &frequency) == 1)
      ) {
         if (cpuid < 0 || (unsigned int)cpuid > (super->existingCPUs - 1)) {
            continue;
         }

         CPUData* cpuData = &(this->cpuData[cpuid + 1]);
         /* do not override sysfs data */
         if (!isNonnegative(cpuData->frequency)) {
            cpuData->frequency = frequency;
         }
         numCPUsWithFrequency++;
         totalFrequency += frequency;
      } else if (buffer[0] == '\n') {
         cpuid = -1;
      }
   }
   fclose(file);

   if (numCPUsWithFrequency > 0) {
      this->cpuData[0].frequency = totalFrequency / numCPUsWithFrequency;
   }
}

static void LinuxMachine_fetchCPUTopologyFromCPUinfo(LinuxMachine* this) {
   const Machine* super = &this->super;

   FILE* file = fopen(PROCCPUINFOFILE, "r");
   if (file == NULL)
      return;

   int cpuid = -1;
   int coreid = -1;
   int physicalid = -1;

   int max_physicalid = -1;
   int max_coreid = -1;

   while (!feof(file)) {
      char *buffer = String_readLine(file);
      if (!buffer)
         break;

      if (buffer[0] == '\0') {	/* empty line after each cpu */
         if (cpuid >= 0 && (unsigned int)cpuid < super->existingCPUs) {
            CPUData* cpuData = &(this->cpuData[cpuid + 1]);
            cpuData->coreID = coreid;
            cpuData->physicalID = physicalid;

            if (coreid > max_coreid)
               max_coreid = coreid;
            if (physicalid > max_physicalid)
               max_physicalid = physicalid;

            cpuid = -1;
            coreid = -1;
            physicalid = -1;
         }
      } else if (String_startsWith(buffer, "processor")) {
         sscanf(buffer, "processor : %d", &cpuid);
      } else if (String_startsWith(buffer, "physical id")) {
         sscanf(buffer, "physical id : %d", &physicalid);
      } else if (String_startsWith(buffer, "core id")) {
         sscanf(buffer, "core id : %d", &coreid);
      }

      free(buffer);
   }

   this->maxPhysicalID = max_physicalid;
   this->maxCoreID = max_coreid;

   fclose(file);
}

static void LinuxMachine_assignCCDs(LinuxMachine* this, int ccds) {
   /* For AMD k10temp/zenpower, temperatures are provided for CCDs only,
      which is an aggregate of multiple cores.
      There's no obvious mapping between hwmon sensors and sockets and CCDs.
      Assume both are iterated in order.
      Hypothesis: Each CCD has same size N = #Cores/#CCD
      and is assigned N coreID in sequence.
      Also assume all CPUs have same number of CCDs. */

   const Machine* super = &this->super;
   CPUData *cpus = this->cpuData;

   if (ccds == 0) {
      for (size_t i = 0; i < super->existingCPUs + 1; i++) {
         cpus[i].ccdID = -1;
      }
      return;
   }

   int coresPerCCD = super->existingCPUs / ccds;

   int ccd = 0;
   int nc = coresPerCCD;
   for (int p = 0; p <= (int)this->maxPhysicalID; p++) {
      for (int c = 0; c <= (int)this->maxCoreID; c++) {
         for (size_t i = 1; i <= super->existingCPUs; i++) {
            if (cpus[i].physicalID != p || cpus[i].coreID != c)
               continue;

            cpus[i].ccdID = ccd;

            if (--nc <= 0) {
               nc = coresPerCCD;
               ccd++;
            }
         }
      }
   }
}

static void LinuxMachine_computeThreadIndices(LinuxMachine* this) {
   /* For SMT/Hyperthreading: compute the thread index for each CPU.
      CPUs sharing the same physicalID and coreID are SMT siblings.
      threadIndex is 0 for the first thread, 1 for the second, etc. */

   const Machine* super = &this->super;
   CPUData* cpus = this->cpuData;

   /* CPU 0 is the average, skip it. For each CPU, count how many
      lower-indexed CPUs share the same physicalID and coreID. */
   for (size_t i = 1; i <= super->existingCPUs; i++) {
      int threadIndex = 0;
      for (size_t j = 1; j < i; j++) {
         if (cpus[i].physicalID == cpus[j].physicalID &&
             cpus[i].coreID == cpus[j].coreID) {
            threadIndex++;
         }
      }
      cpus[i].threadIndex = threadIndex;
   }

   /* Now compute a normalized physical core index for each CPU.
      On many systems, this index will match the following:
        physicalID*(maxCoreID+1)+coreID
      But there are some systems where this is not true, either
      because CoreIDs are not contiguous or because cpus are
      enumerated in an alternative order, or both. */
   int maxCoreIndex = 0;
   for (size_t i = 1; i <= super->existingCPUs; i++) {
      cpus[i].coreIndex = maxCoreIndex++;
      for (size_t j = i - 1; j >= 1; j--) {
         if (cpus[i].physicalID == cpus[j].physicalID &&
             cpus[i].coreID == cpus[j].coreID) {
            assert(cpus[i].threadIndex != cpus[j].threadIndex);
            cpus[i].coreIndex = cpus[j].coreIndex;
            maxCoreIndex--;
            break;
         }
      }
   }

   /* Set core & thread indices to zero for cpu0 (average) */
   cpus[0].coreIndex = 0;
   cpus[0].threadIndex = 0;
}

static void LinuxMachine_scanCPUFrequency(LinuxMachine* this) {
   const Machine* super = &this->super;

   for (unsigned int i = 0; i <= super->existingCPUs; i++)
      this->cpuData[i].frequency = NAN;

   if (scanCPUFrequencyFromSysCPUFreq(this) == 0)
      return;

   scanCPUFrequencyFromCPUinfo(this);
}

void Machine_scan(Machine* super) {
   LinuxMachine* this = (LinuxMachine*) super;

   LinuxMachine_scanMemoryInfo(this);
   LinuxMachine_scanZswapInfo(this);
   LinuxMachine_scanHugePages(this);
   LinuxMachine_scanZfsArcstats(this);
   LinuxMachine_scanZramInfo(this);
   LinuxMachine_scanCPUTime(this);

   const Settings* settings = super->settings;
   if (settings->showCPUFrequency
#ifdef HAVE_SENSORS_SENSORS_H
       || settings->showCPUTemperature
#endif
   )
      LinuxMachine_scanCPUFrequency(this);

   #ifdef HAVE_SENSORS_SENSORS_H
   if (settings->showCPUTemperature)
      LibSensors_getCPUTemperatures(this->cpuData, super->existingCPUs, super->activeCPUs);
   #endif
}

Machine* Machine_new(UsersTable* usersTable, uid_t userId) {
   LinuxMachine* this = xCalloc(1, sizeof(LinuxMachine));
   Machine* super = &this->super;

   Machine_init(super, usersTable, userId);

   // Initialize page size
   long pageSize = sysconf(_SC_PAGESIZE);
   if (pageSize <= 0)
      CRT_fatalError("Cannot get pagesize by sysconf(_SC_PAGESIZE)");
   this->pageSize = (size_t)pageSize;
   this->pageSizeKB = this->pageSize / ONE_K;

   // Initialize clock ticks
   if ((this->jiffies = sysconf(_SC_CLK_TCK)) == -1)
      CRT_fatalError("Cannot get clock ticks by sysconf(_SC_CLK_TCK)");

   // Read btime (the kernel boot time, as number of seconds since the epoch)
   FILE* statfile = fopen(PROCSTATFILE, "r");
   if (statfile == NULL)
      CRT_fatalError("Cannot open " PROCSTATFILE);

   this->boottime = -1;

   while (true) {
      char buffer[PROC_LINE_LENGTH + 1];
      if (fgets(buffer, sizeof(buffer), statfile) == NULL)
         break;
      if (String_startsWith(buffer, "btime ") == false)
         continue;
      if (sscanf(buffer, "btime %lld\n", &this->boottime) == 1)
         break;
      CRT_fatalError("Failed to parse btime from " PROCSTATFILE);
   }
   fclose(statfile);

   if (this->boottime == -1)
      CRT_fatalError("No btime in " PROCSTATFILE);

   // Initialize CPU count
   LinuxMachine_updateCPUcount(this);

   // Fetch CPU topology
   int ccds = 0;
   LinuxMachine_fetchCPUTopologyFromCPUinfo(this);
   #ifdef HAVE_SENSORS_SENSORS_H
   ccds = LibSensors_countCCDs();
   #endif
   LinuxMachine_assignCCDs(this, ccds);
   LinuxMachine_computeThreadIndices(this);
   LinuxMachine_fetchCPUCoreTypes(this);

   return super;
}

void Machine_delete(Machine* super) {
   LinuxMachine* this = (LinuxMachine*) super;
   GPUEngineData* gpuEngineData = this->gpuEngineData;

   Machine_done(super);

   while (gpuEngineData) {
      GPUEngineData* next = gpuEngineData->next;
      free(gpuEngineData->key);
      free(gpuEngineData);
      gpuEngineData = next;
   }

   free(this->typeFetchOnline);
   free(this->cpuData);
   free(this);
}

bool Machine_isCPUonline(const Machine* super, unsigned int id) {
   const LinuxMachine* this = (const LinuxMachine*) super;

   assert(id < super->existingCPUs);
   return this->cpuData[id + 1].online;
}

int Machine_getCPUPhysicalCoreID(const Machine* super, unsigned int id) {
   const LinuxMachine* this = (const LinuxMachine*) super;

   assert(id < super->existingCPUs);
   return this->cpuData[id + 1].coreIndex;
}

int Machine_getCPUThreadIndex(const Machine* super, unsigned int id) {
   const LinuxMachine* this = (const LinuxMachine*) super;

   assert(id < super->existingCPUs);
   return this->cpuData[id + 1].threadIndex;
}

CPUCoreType Machine_getCPUCoreType(const Machine* super, unsigned int id) {
   const LinuxMachine* this = (const LinuxMachine*) super;

   assert(id < super->existingCPUs);
   return this->cpuData[id + 1].coreType;
}
