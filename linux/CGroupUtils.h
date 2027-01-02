#ifndef HEADER_CGroupUtils
#define HEADER_CGroupUtils
/*
htop - CGroupUtils.h
(C) 2021 htop dev team
Released under the GNU GPLv2+, see the COPYING file
in the source distribution for its full text.
*/

#include <stdbool.h>


char* CGroup_filterName(const char* cgroup);
char* CGroup_filterContainer(const char* cgroup);
char* CGroup_filterMembershipList(const char* memberships, bool containersOnly);

#endif /* HEADER_CGroupUtils */
