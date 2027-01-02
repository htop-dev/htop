/*
htop - darwin/MemoryPressureMeter.c
(C) 2026 htop dev team
Released under the GNU GPLv2+, see the COPYING file
in the source distribution for its full text.
*/

#include "config.h" // IWYU pragma: keep

#include "darwin/MemoryPressureMeter.h"

#include <math.h>
#include <stddef.h>
#include <sys/sysctl.h>

#include "CRT.h"
#include "Macros.h"
#include "Object.h"
#include "RichString.h"
#include "XUtils.h"


/* Levels reported by kern.memorystatus_vm_pressure_level,
 * the same values as DISPATCH_MEMORYPRESSURE_* in <dispatch/source.h> */
enum {
   MEMORY_PRESSURE_NORMAL   = 0x01,
   MEMORY_PRESSURE_WARN     = 0x02,
   MEMORY_PRESSURE_CRITICAL = 0x04,
};

static const int MemoryPressureMeter_attributes[] = {
   METER_VALUE_OK
};

static const int Warn_attributes[] = {
   METER_VALUE_WARN
};

static const int Critical_attributes[] = {
   METER_VALUE_ERROR
};

static void MemoryPressureMeter_updateValues(Meter* this) {
   unsigned int level;
   size_t levelLen = sizeof(level);
   unsigned int freePercent;
   size_t freeLen = sizeof(freePercent);

   if (sysctlbyname("kern.memorystatus_vm_pressure_level", &level, &levelLen, NULL, 0) != 0 ||
       sysctlbyname("kern.memorystatus_level", &freePercent, &freeLen, NULL, 0) != 0 ||
       freePercent > 100) {
      this->values[0] = NAN;
      this->curAttributes = NULL;
      xSnprintf(this->txtBuffer, sizeof(this->txtBuffer), "N/A");
      return;
   }

   /* the bar fills up as the share of memory the kernel considers available shrinks */
   this->values[0] = 100.0 - freePercent;

   const char* name;
   switch (level) {
      case MEMORY_PRESSURE_NORMAL:
         name = "Normal";
         this->curAttributes = MemoryPressureMeter_attributes;
         break;
      case MEMORY_PRESSURE_WARN:
         name = "Warning";
         this->curAttributes = Warn_attributes;
         break;
      case MEMORY_PRESSURE_CRITICAL:
         name = "Critical";
         this->curAttributes = Critical_attributes;
         break;
      default:
         name = "Unknown";
         this->curAttributes = NULL;
         break;
   }

   xSnprintf(this->txtBuffer, sizeof(this->txtBuffer), "%s, %u%% free", name, freePercent);
}

static void MemoryPressureMeter_display(const Object* cast, RichString* out) {
   const Meter* this = (const Meter*)cast;

   int attr = METER_TEXT;
   if (isNonnegative(this->values[0]))
      attr = this->curAttributes ? this->curAttributes[0] : Meter_attributes(this)[0];

   RichString_appendAscii(out, CRT_colors[attr], this->txtBuffer);
}

static const char* MemoryPressureMeter_getCaption(const Meter* this) {
   /* bar and graph modes only show the first three characters of the caption,
    * which would read "Mem" and be mistaken for the memory meter */
   if (this->mode == BAR_METERMODE || this->mode == GRAPH_METERMODE)
      return "MPr";

   return this->caption;
}

const MeterClass MemoryPressureMeter_class = {
   .super = {
      .extends = Class(Meter),
      .delete = Meter_delete,
      .display = MemoryPressureMeter_display,
   },
   .updateValues = MemoryPressureMeter_updateValues,
   .getCaption = MemoryPressureMeter_getCaption,
   .defaultMode = TEXT_METERMODE,
   .supportedModes = METERMODE_DEFAULT_SUPPORTED,
   .maxItems = 1,
   .isPercentChart = true,
   .total = 100.0,
   .attributes = MemoryPressureMeter_attributes,
   .name = "MemoryPressure",
   .uiName = "Memory pressure",
   .description = "Memory pressure level and share of memory still available",
   .caption = "Memory pressure: "
};
