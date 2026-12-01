/*
htop - DetailsScreen.c
(C) 2026 htop dev team
Released under the GNU GPLv2+, see the COPYING file
in the source distribution for its full text.
*/

#include "config.h" // IWYU pragma: keep

#include "DetailsScreen.h"

#include <limits.h>
#include <stdint.h>

#include "DynamicColumn.h"
#include "Object.h"
#include "Platform.h"
#include "Process.h"
#include "ProcessTable.h"
#include "RichString.h"
#include "Settings.h"
#include "XUtils.h"

static void checkDynamicNameWidth(ht_key_t ATTR_UNUSED key, void* value, void* maxToUpdate) {
   size_t* result = maxToUpdate;
   DynamicColumn* column = value;

   const char* willDisplay = column->heading ? column->heading : column->name;
   size_t current = 0;
   if (willDisplay != NULL)
      current = strlen(willDisplay);

   if (current > *result)
      *result = current;
}

static int computeStatisticNameWidth(const Machine* host) {
   size_t max = 0;
   for (int i = 1; i < LAST_PROCESSFIELD; i++) {
      if (!Process_fields[i].name)
         continue;

      size_t current = strlen(Process_fields[i].name);
      if (current > max)
         max = current;
   }

   Hashtable_foreach(host->settings->dynamicColumns, checkDynamicNameWidth, &max);

   return (int) max;
}

DetailsScreen* DetailsScreen_new(const Process* process, Machine* host, bool pauseUpdates) {
   DetailsScreen* this = AllocThis(DetailsScreen);
   this->host = host;
   this->statsWidth = computeStatisticNameWidth(host);
   this->pid = Process_getPid(process);

   this->commandString = xStrdup(Process_getCommand(process));
   String_stripControlChars(this->commandString);

   this->doUpdates = !pauseUpdates;

   Platform_gettime_realtime(&host->realtime, &host->realtimeMs);
   this->lastUpdate = ((double)host->realtime.tv_sec * 10) + ((double)host->realtime.tv_nsec / 100000000L);

   char* headerBuffer;
   xAsprintf(&headerBuffer, "%*s VALUE", this->statsWidth, "STATISTIC");
   InfoScreen_init(&this->super, process, NULL, LINES - 2, headerBuffer);
   free(headerBuffer);
   return this;
}

void DetailsScreen_delete(Object* this) {
   free(((DetailsScreen*) this)->commandString);
   this = (Object*) InfoScreen_done((InfoScreen*) this);
   free(this);
}

static void DetailsScreen_draw(InfoScreen* super) {
   DetailsScreen* this = (DetailsScreen*) super;
   InfoScreen_drawTitled(super, "Details of process %d - %s", this->pid, this->commandString);
}

static char* duplicateRichStringToChar(const RichString* in) {
   size_t richStringIndex = 0;
   while (RichString_getCharVal(*in, richStringIndex) == ' ')
      richStringIndex++;

   size_t bufferLength = (RichString_size(in) - richStringIndex + 1);
   #ifdef HAVE_LIBNCURSESW
   bufferLength *= MB_LEN_MAX;
   #endif
   char* buffer = xCalloc((bufferLength + 1), sizeof(char));

   for (size_t i = 0; i < bufferLength; i++) {
      #ifdef HAVE_LIBNCURSESW
      size_t offset = wctomb(&buffer[i], RichString_getCharVal(*in, richStringIndex));
      i += offset - 1;
      #else
      buffer[i] = RichString_getCharVal(*in, richStringIndex);
      #endif
      richStringIndex++;
   }
   return buffer;
}

static void addStatistic(InfoScreen* super, const char* name, const char* result) {
   DetailsScreen* this = (DetailsScreen*) super;

   char* entry = NULL;
   xAsprintf(&entry, "%*s %s", this->statsWidth, name, result);
   InfoScreen_addLine(super, entry);
   free(entry);
}

static void addDynamicColumn(ht_key_t key, void* value, void* infoScreen) {
   InfoScreen* super = infoScreen;
   DynamicColumn* column = value;
   const char* label = column->heading ? column->heading : column->name;
   RichString_begin(item);

   DynamicColumn_writeField(super->process, &item, key);
   char* extractedString = duplicateRichStringToChar(&item);
   addStatistic(super, label, extractedString);

   free(extractedString);
   RichString_delete(&item);
}

static void DetailsScreen_scan(InfoScreen* super) {
   Panel* panel = super->display;
   DetailsScreen* this = (DetailsScreen*) super;
   int idx = Panel_getSelectedIndex(panel);
   const int currentScrollV = panel->scrollV;
   Panel_prune(panel);
   Vector_prune(super->lines);

   if (this->doUpdates) {
      uint32_t oldFlags = this->host->settings->ss->flags;
      this->host->settings->ss->flags = UINT32_MAX;
      Machine_scan(this->host);
      Machine_scanTables(this->host);
      this->host->settings->ss->flags = oldFlags;
   }

   // Must reacquire instead of getting from super since Machine_scan could detect a killed process
   // If the process is killed, super->process points to freed memory!
   super->process = ProcessTable_findProcess((ProcessTable*) this->host->processTable, this->pid);
   if (super->process == NULL) {
      InfoScreen_addLine(super, "This process terminated or was killed.");
      this->doUpdates = false;
      return;
   }

   free(this->commandString);
   this->commandString = xStrdup(Process_getCommand(super->process));
   String_stripControlChars(this->commandString);

   RichString_begin(item);

   const Row* row = (const Row*) super->process;
   for (int i = 1; i < LAST_PROCESSFIELD; i++) {
      if (!Process_fields[i].name)
         continue;

      switch (i) {
         case COMM: {
            addStatistic(super, Process_fields[i].name, this->commandString);
            break;
         }
         case USER:
            if (super->process->user) {
               addStatistic(super, Process_fields[i].name, super->process->user);
            } else {
               char* uidString;
               xAsprintf(&uidString, "%d", super->process->st_uid);
               addStatistic(super, Process_fields[i].name, uidString);
               free(uidString);
            }
            break;
         default:
            As_Row(row)->writeField(row, &item, i);
            char* extractedString = duplicateRichStringToChar(&item);
            addStatistic(super, Process_fields[i].name, extractedString);
            free(extractedString);
            RichString_rewind(&item, RichString_size(&item));
      }
   }

   Hashtable_foreach(this->host->settings->dynamicColumns, addDynamicColumn, super);

   RichString_delete(&item);
   Vector_insertionSort(super->lines);
   Vector_insertionSort(panel->items);
   Panel_setSelected(panel, idx);
   panel->scrollV = currentScrollV;
}

static void DetailsScreen_update(InfoScreen* super) {
   DetailsScreen* this = (DetailsScreen*) super;
   if (!this->doUpdates)
      return;

   Machine* host = this->host;
   Platform_gettime_realtime(&host->realtime, &host->realtimeMs);
   double newTime = ((double)host->realtime.tv_sec * 10) + ((double)host->realtime.tv_nsec / 100000000L);
   double timeSinceUpdate = newTime - this->lastUpdate;

   // Negative time since -> newTime < lastUpdate -> something strange happened to the clock
   // Trigger a refresh in this case so we can get regular updates back on track
   if (timeSinceUpdate < 0 || timeSinceUpdate > host->settings->delay) {
      this->lastUpdate = newTime;
      InfoScreen_scan(super);
      InfoScreen_draw(super);
   }
}

const InfoScreenClass DetailsScreen_class = {
   .super = {
      .extends = Class(Object),
      .delete = DetailsScreen_delete
   },
   .scan = DetailsScreen_scan,
   .draw = DetailsScreen_draw,
   .update = DetailsScreen_update,
};
