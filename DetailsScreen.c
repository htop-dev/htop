/*
htop - DetailsScreen.c
(C) 2026 htop dev team
Released under the GNU GPLv2+, see the COPYING file
in the source distribution for its full text.
*/

#include "config.h" // IWYU pragma: keep

#include "DetailsScreen.h"

#include "Process.h"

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
   DetailsScreen* this = xCalloc(1, sizeof(DetailsScreen));
   Object_setClass(this, Class(DetailsScreen));
   this->statsWidth = computeStatisticNameWidth();
   char headerBuffer[256];
   xSnprintf(headerBuffer, 256, "%*s VALUE", this->statsWidth, "STATISTIC");
   return (DetailsScreen*) InfoScreen_init(&this->super, process, NULL, LINES - 2, headerBuffer);
}

void DetailsScreen_delete(Object* this) {
   free(InfoScreen_done((InfoScreen*)this));
}

static void DetailsScreen_draw(InfoScreen* this) {
   InfoScreen_drawTitled(this, "Details of process %s", Process_getCommand(this->process));
}

static void DetailsScreen_scan(InfoScreen* super) {
   DetailsScreen* this = (DetailsScreen*) super;
   Panel* panel = super->display;
   int idx = Panel_getSelectedIndex(panel);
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
}

const InfoScreenClass DetailsScreen_class = {
   .super = {
      .extends = Class(Object),
      .delete = DetailsScreen_delete
   },
   .scan = DetailsScreen_scan,
   .draw = DetailsScreen_draw
};
