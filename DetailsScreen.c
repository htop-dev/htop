/*
htop - DetailsScreen.c
(C) 2026 htop dev team
Released under the GNU GPLv2+, see the COPYING file
in the source distribution for its full text.
*/

#include "config.h" // IWYU pragma: keep

#include "DetailsScreen.h"

#include "Object.h"
#include "Process.h"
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

DetailsScreen* DetailsScreen_new(const Process* process) {
   DetailsScreen* this = AllocThis(DetailsScreen);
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

static void DetailsScreen_scan(InfoScreen* super) {
   DetailsScreen* this = (DetailsScreen*) super;
   Panel* panel = super->display;
   int idx = Panel_getSelectedIndex(panel);
   const int currentScrollV = panel->scrollV;
   Panel_prune(panel);

   char* entry = NULL;
   for (int i = 1; i < LAST_PROCESSFIELD; i++) {
      if (!Process_fields[i].name)
         continue;
      xAsprintf(&entry, "%*s %ld", this->statsWidth, Process_fields[i].name, strlen(Process_fields[i].name));
      InfoScreen_addLine(super, entry);
      free(entry);
   }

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
