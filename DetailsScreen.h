#ifndef HEADER_DetailsScreen
#define HEADER_DetailsScreen
/*
htop - DetailsScreen.h
(C) 2026 htop dev team
Released under the GNU GPLv2+, see the COPYING file
in the source distribution for its full text.
*/

#include "InfoScreen.h"
#include "Machine.h"
#include "Object.h"
#include "Process.h"

typedef struct DetailsScreen_ {
   InfoScreen super;
   Machine* host;

   bool doUpdates;
   double lastUpdate;
   pid_t pid;
   char* commandString;

   int statsWidth;
} DetailsScreen;

extern const InfoScreenClass DetailsScreen_class;

DetailsScreen* DetailsScreen_new(const Process* process, Machine* host, bool pauseUpdates);

void DetailsScreen_delete(Object* this);

#endif
