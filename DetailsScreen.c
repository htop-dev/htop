/*
htop - DetailsScreen.c
(C) 2026 htop dev team
Released under the GNU GPLv2+, see the COPYING file
in the source distribution for its full text.
*/

#include "config.h" // IWYU pragma: keep

#include "DetailsScreen.h"

#include <limits.h>

#include "Object.h"
#include "Process.h"
#include "ProcessTable.h"
#include "RichString.h"
#include "XUtils.h"

static int computeStatisticNameWidth(void) {
   size_t max = 0;
   for (int i = 1; i < LAST_PROCESSFIELD; i++) {
      if (!Process_fields[i].name)
         continue;

      size_t current = strlen(Process_fields[i].name);
      if (current > max)
         max = current;
   }
   int result = (int) max;
   return result;
}

DetailsScreen* DetailsScreen_new(const Process* process, Machine* host) {
   DetailsScreen* this = AllocThis(DetailsScreen);
   this->host = host;
   this->statsWidth = computeStatisticNameWidth();
   this->pid = Process_getPid(process);

   this->commandString = xStrdup(Process_getCommand(process));
   String_stripControlChars(this->commandString);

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

static void DetailsScreen_scan(InfoScreen* super) {
   Panel* panel = super->display;
   DetailsScreen* this = (DetailsScreen*) super;
   int idx = Panel_getSelectedIndex(panel);
   const int currentScrollV = panel->scrollV;
   Panel_prune(panel);

   // Must reacquire instead of getting from super since Machine_scan could detect a killed process
   // If the process is killed, super->process points to freed memory!
   super->process = ProcessTable_findProcess((ProcessTable*) this->host->processTable, this->pid);
   if (super->process == NULL) {
      InfoScreen_addLine(super, "This process terminated or was killed.");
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

   RichString_delete(&item);
   Vector_insertionSort(super->lines);
   Vector_insertionSort(panel->items);
   Panel_setSelected(panel, idx);
   panel->scrollV = currentScrollV;
}

const InfoScreenClass DetailsScreen_class = {
   .super = {
      .extends = Class(Object),
      .delete = DetailsScreen_delete
   },
   .scan = DetailsScreen_scan,
   .draw = DetailsScreen_draw
};
