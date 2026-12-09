/*
htop - CGroupUtils.c
(C) 2021 htop dev team
Released under the GNU GPLv2+, see the COPYING file
in the source distribution for its full text.
*/

#include "config.h" // IWYU pragma: keep

#include "linux/CGroupUtils.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "Macros.h"
#include "XUtils.h"


static const char* str_slice_suffix = ".slice";
static const char* str_system_slice = "system.slice";
static const char* str_user_slice = "user.slice";
static const char* str_machine_slice = "machine.slice";
static const char* str_user_slice_prefix = "/user-";
static const char* str_system_slice_prefix = "/system-";

static const char* str_lxc_monitor_legacy = "lxc.monitor";
static const char* str_lxc_payload_legacy = "lxc.payload";
static const char* str_lxc_monitor_prefix = "lxc.monitor.";
static const char* str_lxc_payload_prefix = "lxc.payload.";

static const char* str_nspawn_scope_prefix = "machine-";
static const char* str_nspawn_monitor_label = "/supervisor";
static const char* str_nspawn_payload_label = "/payload";

static const char* str_snap_scope_prefix = "snap.";
static const char* str_pod_scope_prefix = "libpod-";
static const char* str_docker_scope_prefix = "docker-";

static const char* str_service_suffix = ".service";
static const char* str_scope_suffix = ".scope";

typedef struct StrBuf_state {
   char* buf;
   size_t size;
   size_t pos;
} StrBuf_state;

typedef bool (*StrBuf_putc_t)(StrBuf_state* p, char c);

static bool StrBuf_putc_count(StrBuf_state* p, ATTR_UNUSED char c) {
   p->pos++;
   return true;
}

static bool StrBuf_putc_write(StrBuf_state* p, char c) {
   if (p->pos >= p->size)
      return false;

   p->buf[p->pos] = c;
   p->pos++;
   return true;
}

static bool StrBuf_putsn(StrBuf_state* p, StrBuf_putc_t w, const char* s, size_t count) {
   for (; count; count--)
      if (!w(p, *s++))
         return false;

   return true;
}

static bool StrBuf_putsz(StrBuf_state* p, StrBuf_putc_t w, const char* s) {
   while (*s)
      if (!w(p, *s++))
         return false;

   return true;
}

static int StrBuf_hexValue(char c) {
   if (c >= '0' && c <= '9')
      return c - '0';
   if (c >= 'a' && c <= 'f')
      return c - 'a' + 10;
   if (c >= 'A' && c <= 'F')
      return c - 'A' + 10;

   return -1;
}

static bool StrBuf_isFormatCodepoint(uint32_t codepoint) {
   return
      codepoint == 0x00ad ||
      (codepoint >= 0x0600 && codepoint <= 0x0605) ||
      codepoint == 0x061c ||
      codepoint == 0x06dd ||
      codepoint == 0x070f ||
      (codepoint >= 0x0890 && codepoint <= 0x0891) ||
      codepoint == 0x08e2 ||
      codepoint == 0x180e ||
      (codepoint >= 0x200b && codepoint <= 0x200f) ||
      (codepoint >= 0x202a && codepoint <= 0x202e) ||
      (codepoint >= 0x2060 && codepoint <= 0x2064) ||
      (codepoint >= 0x2066 && codepoint <= 0x206f) ||
      codepoint == 0xfeff ||
      (codepoint >= 0xfff9 && codepoint <= 0xfffb) ||
      codepoint == 0x110bd ||
      codepoint == 0x110cd ||
      (codepoint >= 0x13430 && codepoint <= 0x1343f) ||
      (codepoint >= 0x1bca0 && codepoint <= 0x1bca3) ||
      (codepoint >= 0x1d173 && codepoint <= 0x1d17a) ||
      codepoint == 0xe0001 ||
      (codepoint >= 0xe0020 && codepoint <= 0xe007f);
}

static bool StrBuf_isSafePrintableCodepoint(uint32_t codepoint) {
   return
      codepoint >= 0x20 &&
      codepoint <= 0x10ffff &&
      codepoint != 0x7f &&
      !(codepoint >= 0x0080 && codepoint <= 0x009f) &&
      !(codepoint >= 0xd800 && codepoint <= 0xdfff) &&
      codepoint != 0x2028 &&
      codepoint != 0x2029 &&
      !(codepoint >= 0xfdd0 && codepoint <= 0xfdef) &&
      !StrBuf_isFormatCodepoint(codepoint) &&
      (codepoint & 0xffff) < 0xfffe;
}

static bool StrBuf_putesn(StrBuf_state* p, StrBuf_putc_t w, const char* s, size_t count) {
   while (count) {
      if (count >= 4 && s[0] == '\\' && s[1] == 'x') {
         const int high = StrBuf_hexValue(s[2]);
         const int low = StrBuf_hexValue(s[3]);

         if (high >= 0 && low >= 0) {
            const unsigned char value = (unsigned char) ((high << 4) | low);

            if (
               value >= 32 && value < 127 &&
               value != '[' && value != ']' &&
               value != '/' && value != '\\'
            ) {
               if (!w(p, (char) value))
                  return false;

               s += 4;
               count -= 4;
               continue;
            }

            size_t sequenceLen = 0;
            uint32_t codepoint = 0;
            if (value >= 0xc2 && value <= 0xdf) {
               sequenceLen = 2;
               codepoint = value & 0x1f;
            } else if (value >= 0xe0 && value <= 0xef) {
               sequenceLen = 3;
               codepoint = value & 0x0f;
            } else if (value >= 0xf0 && value <= 0xf4) {
               sequenceLen = 4;
               codepoint = value & 0x07;
            }

            if (sequenceLen && count >= sequenceLen * 4) {
               unsigned char bytes[4] = { value };
               bool valid = true;
               for (size_t i = 1; i < sequenceLen; i++) {
                  const char* escapedByte = s + i * 4;
                  if (escapedByte[0] != '\\' || escapedByte[1] != 'x') {
                     valid = false;
                     break;
                  }

                  const int byteHigh = StrBuf_hexValue(escapedByte[2]);
                  const int byteLow = StrBuf_hexValue(escapedByte[3]);
                  if (byteHigh < 0 || byteLow < 0) {
                     valid = false;
                     break;
                  }

                  bytes[i] = (unsigned char) ((byteHigh << 4) | byteLow);
                  if (bytes[i] < 0x80 || bytes[i] > 0xbf) {
                     valid = false;
                     break;
                  }
                  codepoint = (codepoint << 6) | (bytes[i] & 0x3f);
               }

               const uint32_t minimum = sequenceLen == 2 ? 0x80 :
                  sequenceLen == 3 ? 0x800 : 0x10000;
               if (codepoint < minimum || !StrBuf_isSafePrintableCodepoint(codepoint))
                  valid = false;

               if (valid) {
                  for (size_t i = 0; i < sequenceLen; i++)
                     if (!w(p, (char) bytes[i]))
                        return false;

                  s += sequenceLen * 4;
                  count -= sequenceLen * 4;
                  continue;
               }
            }
         }
      }

      if (!w(p, *s++))
         return false;

      count--;
   }

   return true;
}

static bool Label_checkEqual(const char* labelStart, size_t labelLen, const char* expected) {
   return labelLen == strlen(expected) && String_startsWith(labelStart, expected);
}

static bool Label_checkPrefix(const char* labelStart, size_t labelLen, const char* expected) {
   return labelLen > strlen(expected) && String_startsWith(labelStart, expected);
}

static bool Label_checkSuffix(const char* labelStart, size_t labelLen, const char* expected) {
   return labelLen > strlen(expected) && String_startsWith(labelStart + labelLen - strlen(expected), expected);
}

static bool CGroup_filterName_internal(const char* cgroup, StrBuf_state* s, StrBuf_putc_t w) {
   while (*cgroup) {
      if ('/' == *cgroup) {
         while ('/' == *cgroup)
            cgroup++;

         if (!w(s, '/'))
            return false;

         continue;
      }

      const char* labelStart = cgroup;
      const char* nextSlash = String_strchrnul(labelStart, '/');
      const size_t labelLen = nextSlash - labelStart;

      if (Label_checkEqual(labelStart, labelLen, str_system_slice)) {
         cgroup = nextSlash;

         if (!StrBuf_putsz(s, w, "[S]"))
            return false;

         if (String_startsWith(cgroup, str_system_slice_prefix)) {
            cgroup = String_strchrnul(cgroup + 1, '/');
            continue;
         }

         continue;
      }

      if (Label_checkEqual(labelStart, labelLen, str_machine_slice)) {
         cgroup = nextSlash;

         if (!StrBuf_putsz(s, w, "[M]"))
            return false;

         continue;
      }

      if (Label_checkEqual(labelStart, labelLen, str_user_slice)) {
         cgroup = nextSlash;

         if (!StrBuf_putsz(s, w, "[U]"))
            return false;

         if (!String_startsWith(cgroup, str_user_slice_prefix))
            continue;

         const char* userSliceSlash = String_strchrnul(cgroup + strlen(str_user_slice_prefix), '/');
         const char* sliceSpec = userSliceSlash - strlen(str_slice_suffix);

         if (!String_startsWith(sliceSpec, str_slice_suffix))
            continue;

         const size_t sliceNameLen = sliceSpec - (cgroup + strlen(str_user_slice_prefix));

         s->pos--;
         if (!w(s, ':'))
            return false;

         if (!StrBuf_putsn(s, w, cgroup + strlen(str_user_slice_prefix), sliceNameLen))
            return false;

         if (!w(s, ']'))
            return false;

         cgroup = userSliceSlash;

         continue;
      }

      if (Label_checkSuffix(labelStart, labelLen, str_slice_suffix)) {
         const size_t sliceNameLen = labelLen - strlen(str_slice_suffix);

         if (!w(s, '['))
            return false;

         if (!StrBuf_putsn(s, w, cgroup, sliceNameLen))
            return false;

         if (!w(s, ']'))
            return false;

         cgroup = nextSlash;

         continue;
      }

      if (Label_checkPrefix(labelStart, labelLen, str_lxc_payload_prefix)) {
         const size_t cgroupNameLen = labelLen - strlen(str_lxc_payload_prefix);

         if (!StrBuf_putsz(s, w, "[lxc:"))
            return false;

         if (!StrBuf_putsn(s, w, cgroup + strlen(str_lxc_payload_prefix), cgroupNameLen))
            return false;

         if (!w(s, ']'))
            return false;

         cgroup = nextSlash;

         continue;
      }

      if (Label_checkPrefix(labelStart, labelLen, str_lxc_monitor_prefix)) {
         const size_t cgroupNameLen = labelLen - strlen(str_lxc_monitor_prefix);

         if (!StrBuf_putsz(s, w, "[LXC:"))
            return false;

         if (!StrBuf_putsn(s, w, cgroup + strlen(str_lxc_monitor_prefix), cgroupNameLen))
            return false;

         if (!w(s, ']'))
            return false;

         cgroup = nextSlash;

         continue;
      }

      // LXC legacy cgroup naming
      if (Label_checkEqual(labelStart, labelLen, str_lxc_monitor_legacy) ||
         Label_checkEqual(labelStart, labelLen, str_lxc_payload_legacy)) {
         bool isMonitor = Label_checkEqual(labelStart, labelLen, str_lxc_monitor_legacy);

         labelStart = nextSlash;
         while (*labelStart == '/')
            labelStart++;

         nextSlash = String_strchrnul(labelStart, '/');
         if (nextSlash - labelStart > 0) {
            if (!StrBuf_putsz(s, w, isMonitor ? "[LXC:" : "[lxc:"))
               return false;

            if (!StrBuf_putsn(s, w, labelStart, nextSlash - labelStart))
               return false;

            if (!w(s, ']'))
               return false;

            cgroup = nextSlash;
            continue;
         }

         labelStart = cgroup;
         nextSlash = labelStart + labelLen;
      }

      if (Label_checkSuffix(labelStart, labelLen, str_service_suffix)) {
         const size_t serviceNameLen = labelLen - strlen(str_service_suffix);

         if (String_startsWith(cgroup, "user@")) {
            cgroup = nextSlash;

            while (*cgroup == '/')
               cgroup++;

            continue;
         }

         if (!StrBuf_putsn(s, w, cgroup, serviceNameLen))
            return false;

         cgroup = nextSlash;

         continue;
      }

      if (Label_checkSuffix(labelStart, labelLen, str_scope_suffix)) {
         const size_t scopeNameLen = labelLen - strlen(str_scope_suffix);

         if (Label_checkPrefix(labelStart, scopeNameLen, str_nspawn_scope_prefix)) {
            const size_t machineScopeNameLen = scopeNameLen - strlen(str_nspawn_scope_prefix);

            const bool is_monitor = String_startsWith(nextSlash, str_nspawn_monitor_label);

            if (!StrBuf_putsz(s, w, is_monitor ? "[SNC:" : "[snc:"))
               return false;

            if (!StrBuf_putesn(s, w, cgroup + strlen(str_nspawn_scope_prefix), machineScopeNameLen))
               return false;

            if (!w(s, ']'))
               return false;

            cgroup = nextSlash;
            if (String_startsWith(nextSlash, str_nspawn_monitor_label))
               cgroup += strlen(str_nspawn_monitor_label);
            else if (String_startsWith(nextSlash, str_nspawn_payload_label))
               cgroup += strlen(str_nspawn_payload_label);

            continue;
         } else if (Label_checkPrefix(labelStart, scopeNameLen, str_snap_scope_prefix)) {
            const char* nextDot = String_strchrnul(labelStart + strlen(str_snap_scope_prefix), '.');

            if (!StrBuf_putsz(s, w, "!snap:"))
               return false;

            if (nextDot >= labelStart + scopeNameLen) {
               nextDot = labelStart + scopeNameLen;
            }

            if (!StrBuf_putsn(s, w, labelStart + strlen(str_snap_scope_prefix), nextDot - (labelStart + strlen(str_snap_scope_prefix))))
               return false;

            cgroup = nextSlash;

            continue;
         } else if (Label_checkPrefix(labelStart, scopeNameLen, str_pod_scope_prefix)) {
            const char* nextDot = String_strchrnul(labelStart + strlen(str_pod_scope_prefix), '.');

            if (!StrBuf_putsz(s, w, "!pod:"))
               return false;

            if (nextDot >= labelStart + scopeNameLen) {
               nextDot = labelStart + scopeNameLen;
            }

            if (!StrBuf_putsn(s, w, labelStart + strlen(str_pod_scope_prefix),
               MINIMUM( nextDot - (labelStart + strlen(str_pod_scope_prefix)), 12)))
               return false;

            cgroup = nextSlash;

            continue;
         } else if (Label_checkPrefix(labelStart, scopeNameLen, str_docker_scope_prefix)) {
            const char* nextDot = String_strchrnul(labelStart + strlen(str_docker_scope_prefix), '.');

            if (!StrBuf_putsz(s, w, "!docker:"))
               return false;

            if (nextDot >= labelStart + scopeNameLen) {
               nextDot = labelStart + scopeNameLen;
            }

            if (!StrBuf_putsn(s, w, labelStart + strlen(str_docker_scope_prefix),
               MINIMUM( nextDot - (labelStart + strlen(str_docker_scope_prefix)), 12)))
               return false;

            cgroup = nextSlash;

            continue;
         }

         if (!w(s, '!'))
            return false;

         if (!StrBuf_putsn(s, w, cgroup, scopeNameLen))
            return false;

         cgroup = nextSlash;

         continue;
      }

      // Default behavior: Copy the full label
      cgroup = labelStart;

      if (!StrBuf_putsn(s, w, cgroup, labelLen))
         return false;

      cgroup = nextSlash;
   }

   return true;
}

char* CGroup_filterName(const char* cgroup) {
   StrBuf_state s = {
      .buf = NULL,
      .size = 0,
      .pos = 0,
   };

   if (!CGroup_filterName_internal(cgroup, &s, StrBuf_putc_count)) {
      return NULL;
   }

   s.buf = xCalloc(s.pos + 1, sizeof(char));
   s.size = s.pos;
   s.pos = 0;

   if (!CGroup_filterName_internal(cgroup, &s, StrBuf_putc_write)) {
      free(s.buf);
      return NULL;
   }

   s.buf[s.size] = '\0';
   return s.buf;
}

static bool CGroup_filterContainer_internal(const char* cgroup, StrBuf_state* s, StrBuf_putc_t w) {
   while (*cgroup) {
      if ('/' == *cgroup) {
         while ('/' == *cgroup)
            cgroup++;

         continue;
      }

      const char* labelStart = cgroup;
      const char* nextSlash = String_strchrnul(labelStart, '/');
      const size_t labelLen = nextSlash - labelStart;

      if (Label_checkPrefix(labelStart, labelLen, str_lxc_payload_prefix)) {
         const size_t cgroupNameLen = labelLen - strlen(str_lxc_payload_prefix);

         if (!StrBuf_putsz(s, w, "/lxc:"))
            return false;

         if (!StrBuf_putsn(s, w, cgroup + strlen(str_lxc_payload_prefix), cgroupNameLen))
            return false;

         cgroup = nextSlash;

         continue;
      }

      // LXC legacy cgroup naming
      if (Label_checkEqual(labelStart, labelLen, str_lxc_payload_legacy)) {
         labelStart = nextSlash;
         while (*labelStart == '/')
            labelStart++;

         nextSlash = String_strchrnul(labelStart, '/');
         if (nextSlash - labelStart > 0) {
            if (!StrBuf_putsz(s, w, "/lxc:"))
               return false;

            if (!StrBuf_putsn(s, w, labelStart, nextSlash - labelStart))
               return false;

            cgroup = nextSlash;
            continue;
         }

         labelStart = cgroup;
         nextSlash = labelStart + labelLen;
      }

      if (Label_checkSuffix(labelStart, labelLen, str_scope_suffix)) {
         const size_t scopeNameLen = labelLen - strlen(str_scope_suffix);

         if (Label_checkPrefix(labelStart, scopeNameLen, str_nspawn_scope_prefix)) {
            const size_t machineScopeNameLen = scopeNameLen - strlen(str_nspawn_scope_prefix);

            const bool is_monitor = String_startsWith(nextSlash, str_nspawn_monitor_label);

            if (!is_monitor) {
               if (!StrBuf_putsz(s, w, "/snc:"))
                  return false;

               if (!StrBuf_putesn(s, w, cgroup + strlen(str_nspawn_scope_prefix), machineScopeNameLen))
                  return false;
            }

            cgroup = nextSlash;
            if (String_startsWith(nextSlash, str_nspawn_monitor_label))
               cgroup += strlen(str_nspawn_monitor_label);
            else if (String_startsWith(nextSlash, str_nspawn_payload_label))
               cgroup += strlen(str_nspawn_payload_label);

            continue;
         } else if (Label_checkPrefix(labelStart, scopeNameLen, str_pod_scope_prefix)) {
            const char* nextDot = String_strchrnul(labelStart + strlen(str_pod_scope_prefix), '.');

            if (!StrBuf_putsz(s, w, "/pod:"))
               return false;

            if (nextDot >= labelStart + scopeNameLen) {
               nextDot = labelStart + scopeNameLen;
            }

            if (!StrBuf_putsn(s, w, labelStart + strlen(str_pod_scope_prefix),
               MINIMUM( nextDot - (labelStart + strlen(str_pod_scope_prefix)), 12)))
               return false;

            cgroup = nextSlash;

            continue;
         } else if (Label_checkPrefix(labelStart, scopeNameLen, str_docker_scope_prefix)) {
            const char* nextDot = String_strchrnul(labelStart + strlen(str_docker_scope_prefix), '.');

            if (!StrBuf_putsz(s, w, "!docker:"))
               return false;

            if (nextDot >= labelStart + scopeNameLen) {
               nextDot = labelStart + scopeNameLen;
            }

            if (!StrBuf_putsn(s, w, labelStart + strlen(str_docker_scope_prefix),
               MINIMUM( nextDot - (labelStart + strlen(str_docker_scope_prefix)), 12)))
               return false;

            cgroup = nextSlash;

            continue;
         }

         cgroup = nextSlash;

         continue;
      }

      cgroup = nextSlash;
   }

   return true;
}

char* CGroup_filterContainer(const char* cgroup) {
   StrBuf_state s = {
      .buf = NULL,
      .size = 0,
      .pos = 0,
   };

   if (!CGroup_filterContainer_internal(cgroup, &s, StrBuf_putc_count)) {
      return NULL;
   }

   if (!s.pos) {
      return xStrdup("/");
   }

   s.buf = xCalloc(s.pos + 1, sizeof(char));
   s.size = s.pos;
   s.pos = 0;

   if (!CGroup_filterContainer_internal(cgroup, &s, StrBuf_putc_write)) {
      free(s.buf);
      return NULL;
   }

   s.buf[s.size] = '\0';
   return s.buf;
}
