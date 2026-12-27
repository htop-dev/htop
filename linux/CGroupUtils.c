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
static const char* str_user_name_prefix = "user-";
static const char* str_app_slice = "app.slice";
static const char* str_session_slice = "session.slice";

static const char* str_lxc_monitor_legacy = "lxc.monitor";
static const char* str_lxc_payload_legacy = "lxc.payload";
static const char* str_lxc_monitor_prefix = "lxc.monitor.";
static const char* str_lxc_payload_prefix = "lxc.payload.";

static const char* str_nspawn_scope_prefix = "machine-";
static const char* str_nspawn_monitor_label = "supervisor";
static const char* str_nspawn_payload_label = "payload";

static const char* str_snap_scope_prefix = "snap.";
static const char* str_app_scope_prefix = "app-";
static const char* str_flatpak_scope_prefix = "app-flatpak-";
static const char* str_libpod_scope_prefix = "libpod-";
static const char* str_docker_scope_prefix = "docker-";
static const char* str_libvirt_label = "libvirt";
static const char* str_qemu_prefix = "qemu";
static const char* str_lxc_machine_prefix = "lxc";
static const char* str_session_scope_prefix = "session-";
static const char* str_pve_vm_service_prefix = "qemu-server@";
static const char* str_pve_container_service_prefix = "pve-container@";
static const char* str_user_service_prefix = "user@";

static const char* str_service_suffix = ".service";
static const char* str_scope_suffix = ".scope";

typedef struct StrBuf_state {
   char* buf;
   size_t size;
   size_t pos;
} StrBuf_state;

typedef bool (*StrBuf_putc_t)(StrBuf_state* p, char c);

typedef struct CGroup_span {
   const char* start;
   size_t len;
} CGroup_span;

typedef struct CGroup_pathContext {
   CGroup_span label;
   CGroup_span parent;
   CGroup_span next;
   CGroup_span afterNext;
} CGroup_pathContext;

static bool StrBuf_putc_count(StrBuf_state* p, ATTR_UNUSED char c) {
   if (!p || p->pos >= SIZE_MAX - 1)
      return false;

   p->pos++;
   return true;
}

static bool StrBuf_putc_write(StrBuf_state* p, char c) {
   if (!p || !p->buf || p->pos >= p->size)
      return false;

   p->buf[p->pos] = c;
   p->pos++;
   return true;
}

static bool StrBuf_putsn(StrBuf_state* p, StrBuf_putc_t w, const char* s, size_t count) {
   if (!p || !w || (count && !s))
      return false;

   for (; count; count--)
      if (!w(p, *s++))
         return false;

   return true;
}

static bool StrBuf_putsz(StrBuf_state* p, StrBuf_putc_t w, const char* s) {
   if (!p || !w || !s)
      return false;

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
   if (!p || !w || (count && !s))
      return false;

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
   if (!labelStart || !expected)
      return false;

   const size_t expectedLen = strlen(expected);
   return labelLen == expectedLen && memcmp(labelStart, expected, expectedLen) == 0;
}

static bool Label_checkPrefix(const char* labelStart, size_t labelLen, const char* expected) {
   if (!labelStart || !expected)
      return false;

   const size_t expectedLen = strlen(expected);
   return labelLen > expectedLen && memcmp(labelStart, expected, expectedLen) == 0;
}

static bool Label_checkSuffix(const char* labelStart, size_t labelLen, const char* expected) {
   if (!labelStart || !expected)
      return false;

   const size_t expectedLen = strlen(expected);
   return labelLen > expectedLen &&
      memcmp(labelStart + labelLen - expectedLen, expected, expectedLen) == 0;
}

/* A token keeps source spans and rendering hints, never allocated strings. */
typedef struct CGroup_token {
   const char* namePrefix;
   CGroup_span name;
   CGroup_span nameExtra;
   char nameExtraSeparator;
   const char* nameSuffix;
   const char* containerPrefix;
   CGroup_span container;
   size_t consumed;
   bool emitName;
   bool nameEscaped;
   bool shortApplicationName;
   bool containerEscaped;
   bool userRoot;
   bool userIdentity;
   bool userService;
} CGroup_token;

static bool CGroup_textEqual(CGroup_span left, CGroup_span right) {
   return left.len == right.len && (!left.len ||
      (left.start && right.start && memcmp(left.start, right.start, left.len) == 0));
}

static bool CGroup_isApplicationScope(CGroup_span label) {
   if (!Label_checkSuffix(label.start, label.len, str_scope_suffix))
      return false;

   const size_t scopeNameLen = label.len - strlen(str_scope_suffix);
   return Label_checkPrefix(label.start, scopeNameLen, str_app_scope_prefix);
}

static bool CGroup_isNumeric(CGroup_span value) {
   if (!value.start || !value.len)
      return false;

   for (size_t i = 0; i < value.len; i++)
      if (value.start[i] < '0' || value.start[i] > '9')
         return false;

   return true;
}

static bool CGroup_isUserSlice(CGroup_span label, CGroup_span parent) {
   if (!Label_checkEqual(parent.start, parent.len, str_user_slice) ||
      !Label_checkPrefix(label.start, label.len, str_user_name_prefix) ||
      !Label_checkSuffix(label.start, label.len, str_slice_suffix))
      return false;

   const size_t prefixLen = strlen(str_user_name_prefix);
   const size_t identityLen = label.len - prefixLen - strlen(str_slice_suffix);
   return CGroup_isNumeric((CGroup_span) { label.start + prefixLen, identityLen });
}

static size_t CGroup_compactIdLen(CGroup_span identity) {
   if (!identity.start)
      return 0;

   size_t idLen = 0;
   while (idLen < identity.len && identity.start[idLen] != '.')
      idLen++;

   return idLen < 12 ? idLen : 12;
}

static size_t CGroup_findChar(CGroup_span text, char character) {
   if (!text.start)
      return 0;

   size_t offset = 0;
   while (offset < text.len && text.start[offset] != character)
      offset++;
   return offset;
}

static bool CGroup_isEncodedHyphen(const char* name, size_t nameLen) {
   if (!name || !nameLen)
      return false;

   if (name[0] == '-')
      return true;

   if (nameLen < 4 || name[0] != '\\' || (name[1] != 'x' && name[1] != 'X'))
      return false;

   const int high = StrBuf_hexValue(name[2]);
   const int low = StrBuf_hexValue(name[3]);
   return high >= 0 && low >= 0 && ((high << 4) | low) == '-';
}

static bool CGroup_takeHyphen(const char** name, size_t* nameLen) {
   if (!name || !nameLen || !*name || !*nameLen)
      return false;

   if (!CGroup_isEncodedHyphen(*name, *nameLen))
      return false;

   const size_t hyphenLen = **name == '-' ? 1 : 4;
   *name += hyphenLen;
   *nameLen -= hyphenLen;
   return true;
}

static void CGroup_skipNumericPrefix(const char** name, size_t* nameLen) {
   if (!name || !nameLen || !*name)
      return;

   size_t digitsLen = 0;
   while (digitsLen < *nameLen && (*name)[digitsLen] >= '0' && (*name)[digitsLen] <= '9')
      digitsLen++;

   if (!digitsLen || digitsLen == *nameLen)
      return;

   const char* suffix = *name + digitsLen;
   size_t suffixLen = *nameLen - digitsLen;
   if (!CGroup_takeHyphen(&suffix, &suffixLen) || !suffixLen)
      return;

   *name = suffix;
   *nameLen = suffixLen;
}

static void CGroup_tokenSetName(CGroup_token* token, const char* prefix,
   CGroup_span identity, const char* suffix, bool escaped) {
   token->namePrefix = prefix;
   token->name = identity;
   token->nameSuffix = suffix;
   token->nameEscaped = escaped;
}

static void CGroup_tokenSetBoundary(CGroup_token* token, const char* namePrefix,
   const char* containerPrefix, CGroup_span identity, bool escaped) {
   CGroup_tokenSetName(token, namePrefix, identity, "]", escaped);
   token->containerPrefix = containerPrefix;
   token->container = identity;
   token->containerEscaped = escaped;
}

static size_t CGroup_stripNumericSuffix(CGroup_span identity) {
   if (!identity.start)
      return 0;

   size_t suffixStart = identity.len;
   while (suffixStart && identity.start[suffixStart - 1] >= '0' && identity.start[suffixStart - 1] <= '9')
      suffixStart--;

   if (suffixStart < identity.len && suffixStart > 1 && identity.start[suffixStart - 1] == '-')
      return suffixStart - 1;

   return identity.len;
}

static bool CGroup_setVirtBoundary(CGroup_token* token, CGroup_span machineName, bool monitor) {
   if (!token || !machineName.start || !machineName.len)
      return false;

   const size_t qemuPrefixLen = strlen(str_qemu_prefix);
   const size_t lxcPrefixLen = strlen(str_lxc_machine_prefix);
   const char* identity = machineName.start;
   size_t identityLen = machineName.len;

   if (Label_checkPrefix(machineName.start, machineName.len, str_qemu_prefix)) {
      identity += qemuPrefixLen;
      identityLen -= qemuPrefixLen;
      if (!CGroup_takeHyphen(&identity, &identityLen))
         return false;
      CGroup_skipNumericPrefix(&identity, &identityLen);
      CGroup_tokenSetBoundary(token, monitor ? "[VIRT-QEMU:" : "[virt-qemu:",
         "virt-qemu:", (CGroup_span) { identity, identityLen }, true);
      return true;
   }

   if (Label_checkPrefix(machineName.start, machineName.len, str_lxc_machine_prefix)) {
      identity += lxcPrefixLen;
      identityLen -= lxcPrefixLen;
      if (!CGroup_takeHyphen(&identity, &identityLen))
         return false;
      CGroup_skipNumericPrefix(&identity, &identityLen);
      CGroup_tokenSetBoundary(token, monitor ? "[VIRT-LXC:" : "[virt-lxc:",
         "virt-lxc:", (CGroup_span) { identity, identityLen }, true);
      return true;
   }

   return false;
}

static bool CGroup_hasVirtNumericId(CGroup_span machineName) {
   const size_t qemuPrefixLen = strlen(str_qemu_prefix);
   const size_t lxcPrefixLen = strlen(str_lxc_machine_prefix);
   const char* identity = machineName.start;
   size_t identityLen = machineName.len;

   if (Label_checkPrefix(identity, identityLen, str_qemu_prefix)) {
      identity += qemuPrefixLen;
      identityLen -= qemuPrefixLen;
   } else if (Label_checkPrefix(identity, identityLen, str_lxc_machine_prefix)) {
      identity += lxcPrefixLen;
      identityLen -= lxcPrefixLen;
   } else {
      return false;
   }

   if (!CGroup_takeHyphen(&identity, &identityLen))
      return false;

   size_t numericLen = 0;
   while (numericLen < identityLen && identity[numericLen] >= '0' && identity[numericLen] <= '9')
      numericLen++;
   if (!numericLen || numericLen == identityLen)
      return false;

   identity += numericLen;
   identityLen -= numericLen;
   return CGroup_takeHyphen(&identity, &identityLen) && identityLen > 0;
}

static CGroup_token CGroup_classifyToken(const CGroup_pathContext* path) {
   if (!path || !path->label.start)
      return (CGroup_token) { .consumed = 1, .emitName = false };

   const CGroup_span label = path->label;
   const CGroup_span parent = path->parent;
   const CGroup_span next = path->next;
   const CGroup_span afterNext = path->afterNext;
   const char* labelStart = label.start;
   const size_t labelLen = label.len;

   CGroup_token token = {
      .namePrefix = "",
      .name = { labelStart, labelLen },
      .nameExtra = { NULL, 0 },
      .nameExtraSeparator = ':',
      .nameSuffix = "",
      .containerPrefix = NULL,
      .container = { labelStart, labelLen },
      .consumed = 1,
      .emitName = true,
   };

   if (Label_checkEqual(labelStart, labelLen, str_system_slice)) {
      CGroup_tokenSetName(&token, "[S]", (CGroup_span) { labelStart, 0 }, "", false);
      return token;
   }

   if (Label_checkEqual(labelStart, labelLen, str_machine_slice)) {
      CGroup_tokenSetName(&token, "[M]", (CGroup_span) { labelStart, 0 }, "", false);
      return token;
   }

   if (Label_checkEqual(labelStart, labelLen, str_user_slice)) {
      CGroup_tokenSetName(&token, "[U]", (CGroup_span) { labelStart, 0 }, "", false);
      token.userRoot = true;
      return token;
   }

   if (CGroup_isUserSlice(label, parent)) {
      const char* identity = labelStart + strlen(str_user_name_prefix);
      const size_t identityLen = labelLen - strlen(str_user_name_prefix) - strlen(str_slice_suffix);
      CGroup_tokenSetName(&token, "[U:", (CGroup_span) { identity, identityLen }, "]", false);
      token.userIdentity = true;
      return token;
   }

   if (Label_checkEqual(labelStart, labelLen, str_app_slice) &&
      CGroup_isApplicationScope(next)) {
      token.emitName = false;
      return token;
   }

   if (Label_checkEqual(labelStart, labelLen, str_app_slice)) {
      CGroup_tokenSetName(&token, "[A]", (CGroup_span) { labelStart, 0 }, "", false);
      return token;
   }

   if (Label_checkEqual(labelStart, labelLen, str_session_slice)) {
      CGroup_tokenSetName(&token, "[S]", (CGroup_span) { labelStart, 0 }, "", false);
      return token;
   }

   if (Label_checkPrefix(labelStart, labelLen, str_lxc_payload_prefix)) {
      const CGroup_span identity = {
         labelStart + strlen(str_lxc_payload_prefix),
         labelLen - strlen(str_lxc_payload_prefix),
      };
      CGroup_tokenSetBoundary(&token, "[lxc:", "lxc:", identity, false);
      return token;
   }

   if (Label_checkPrefix(labelStart, labelLen, str_lxc_monitor_prefix)) {
      const CGroup_span identity = {
         labelStart + strlen(str_lxc_monitor_prefix),
         labelLen - strlen(str_lxc_monitor_prefix),
      };
      CGroup_tokenSetName(&token, "[LXC:", identity, "]", false);
      return token;
   }

   if (Label_checkEqual(labelStart, labelLen, "qemu.slice") && !parent.len && !next.len) {
      token.emitName = false;
      return token;
   }

   if (Label_checkSuffix(labelStart, labelLen, str_slice_suffix)) {
      CGroup_tokenSetName(&token, "[", (CGroup_span) { labelStart, labelLen - strlen(str_slice_suffix) }, "]", false);
      return token;
   }

   if (Label_checkEqual(labelStart, labelLen, str_lxc_payload_legacy) ||
      Label_checkEqual(labelStart, labelLen, str_lxc_monitor_legacy)) {
      if (next.len) {
         const bool monitor = Label_checkEqual(labelStart, labelLen, str_lxc_monitor_legacy);
         if (monitor) {
            CGroup_tokenSetName(&token, "[LXC:", next, "]", false);
         } else {
            CGroup_tokenSetBoundary(&token, "[lxc:", "lxc:", next, false);
         }
         token.consumed = 2;
      }
      return token;
   }

   if (Label_checkEqual(labelStart, labelLen, "lxc") &&
      CGroup_isNumeric(next) &&
      Label_checkEqual(afterNext.start, afterNext.len, "ns")) {
      CGroup_tokenSetBoundary(&token, "[lxc:", "lxc:", next, false);
      token.consumed = 2;
      return token;
   }

   if (Label_checkSuffix(labelStart, labelLen, str_service_suffix)) {
      const size_t serviceNameLen = labelLen - strlen(str_service_suffix);

      if (Label_checkPrefix(labelStart, serviceNameLen, str_pve_vm_service_prefix)) {
         const CGroup_span identity = {
            labelStart + strlen(str_pve_vm_service_prefix),
            serviceNameLen - strlen(str_pve_vm_service_prefix),
         };
         CGroup_tokenSetBoundary(&token, "[PVE-VM:", "pve-vm:", identity, false);
         return token;
      }

      if (Label_checkPrefix(labelStart, serviceNameLen, str_pve_container_service_prefix)) {
         const CGroup_span identity = {
            labelStart + strlen(str_pve_container_service_prefix),
            serviceNameLen - strlen(str_pve_container_service_prefix),
         };
         CGroup_tokenSetName(&token, "[PVE-CT:", identity, "]", false);
         return token;
      }

      if (Label_checkPrefix(labelStart, serviceNameLen, str_snap_scope_prefix)) {
         const CGroup_span snapIdentity = {
            labelStart + strlen(str_snap_scope_prefix),
            serviceNameLen - strlen(str_snap_scope_prefix),
         };
         const size_t appSeparator = CGroup_findChar(snapIdentity, '.');
         if (appSeparator > 0 && appSeparator + 1 < snapIdentity.len) {
            const CGroup_span snapName = { snapIdentity.start, appSeparator };
            const CGroup_span appName = {
               snapIdentity.start + appSeparator + 1,
               snapIdentity.len - appSeparator - 1,
            };
            CGroup_tokenSetName(&token, "[SNAP:", snapName, "]", false);
            if (!CGroup_textEqual(snapName, appName)) {
               token.nameExtra = appName;
            }
            return token;
         }
      }

      CGroup_tokenSetName(&token, "", (CGroup_span) { labelStart, serviceNameLen }, "", false);
      if (Label_checkPrefix(labelStart, serviceNameLen, str_user_service_prefix))
         token.userService = true;
      return token;
   }

   if (Label_checkSuffix(labelStart, labelLen, str_scope_suffix)) {
      const size_t scopeNameLen = labelLen - strlen(str_scope_suffix);
      const CGroup_span scopeName = { labelStart, scopeNameLen };

      if (Label_checkEqual(parent.start, parent.len, "qemu.slice") &&
         CGroup_isNumeric(scopeName)) {
         CGroup_tokenSetBoundary(&token, "[PVE-VM:", "pve-vm:", scopeName, false);
         return token;
      }

      if (Label_checkPrefix(labelStart, scopeNameLen, str_session_scope_prefix)) {
         const CGroup_span sessionId = {
            labelStart + strlen(str_session_scope_prefix),
            scopeNameLen - strlen(str_session_scope_prefix),
         };
         if (CGroup_isNumeric(sessionId)) {
            CGroup_tokenSetName(&token, "[S:", sessionId, "]", false);
            return token;
         }
      }

      if (Label_checkPrefix(labelStart, scopeNameLen, str_flatpak_scope_prefix)) {
         CGroup_span identity = {
            labelStart + strlen(str_flatpak_scope_prefix),
            scopeNameLen - strlen(str_flatpak_scope_prefix),
         };
         identity.len = CGroup_stripNumericSuffix(identity);
         CGroup_tokenSetName(&token, "[FLATPAK:", identity, "]", true);
         return token;
      }

      if (Label_checkPrefix(labelStart, scopeNameLen, str_app_scope_prefix)) {
         CGroup_span identity = {
            labelStart + strlen(str_app_scope_prefix),
            scopeNameLen - strlen(str_app_scope_prefix),
         };
         identity.len = CGroup_stripNumericSuffix(identity);
         CGroup_tokenSetName(&token, "[A:", identity, "]", false);
         token.shortApplicationName = true;
         return token;
      }

      if (Label_checkPrefix(labelStart, scopeNameLen, str_docker_scope_prefix)) {
         CGroup_span identity = {
            labelStart + strlen(str_docker_scope_prefix),
            scopeNameLen - strlen(str_docker_scope_prefix),
         };
         identity.len = CGroup_compactIdLen(identity);
         CGroup_tokenSetBoundary(&token, "[docker:", "docker:", identity, false);
         return token;
      }

      if (Label_checkPrefix(labelStart, scopeNameLen, str_libpod_scope_prefix)) {
         CGroup_span identity = {
            labelStart + strlen(str_libpod_scope_prefix),
            scopeNameLen - strlen(str_libpod_scope_prefix),
         };
         identity.len = CGroup_compactIdLen(identity);
         CGroup_tokenSetBoundary(&token, "[podman:", "podman:", identity, false);
         return token;
      }

      if (Label_checkPrefix(labelStart, scopeNameLen, str_snap_scope_prefix)) {
         const CGroup_span identity = {
            labelStart + strlen(str_snap_scope_prefix),
            scopeNameLen - strlen(str_snap_scope_prefix),
         };
         const size_t appSeparator = CGroup_findChar(identity, '.');
         if (appSeparator > 0 && appSeparator + 1 < identity.len) {
            const CGroup_span snapName = { identity.start, appSeparator };
            CGroup_tokenSetName(&token, "[snap:", snapName, "]", false);
            return token;
         }
      }

      if (Label_checkPrefix(labelStart, scopeNameLen, str_nspawn_scope_prefix)) {
         const CGroup_span identity = {
            labelStart + strlen(str_nspawn_scope_prefix),
            scopeNameLen - strlen(str_nspawn_scope_prefix),
         };
         const bool hasLibvirtLabel = Label_checkEqual(next.start, next.len, str_libvirt_label);
         const bool hasNspawnLabel = Label_checkEqual(next.start, next.len, str_nspawn_monitor_label) ||
            Label_checkEqual(next.start, next.len, str_nspawn_payload_label);

         /* A supported machine identity can identify libvirt even without its optional child. */
         const bool lxcMonitor = hasLibvirtLabel &&
            Label_checkPrefix(identity.start, identity.len, str_lxc_machine_prefix);
         if (!hasNspawnLabel && (hasLibvirtLabel || CGroup_hasVirtNumericId(identity)) &&
            CGroup_setVirtBoundary(&token, identity, lxcMonitor)) {
            if (hasLibvirtLabel)
               token.consumed = 2;
            return token;
         }

         const bool monitor = Label_checkEqual(next.start, next.len, str_nspawn_monitor_label);
         if (monitor) {
            CGroup_tokenSetName(&token, "[NSPAWN:", identity, "]", true);
         } else {
            CGroup_tokenSetBoundary(&token, "[nspawn:", "nspawn:", identity, true);
         }
         if (monitor || Label_checkEqual(next.start, next.len, str_nspawn_payload_label))
            token.consumed = 2;
         return token;
      }

      CGroup_tokenSetName(&token, "[", scopeName, "]", false);
      return token;
   }

   return token;
}

static bool CGroup_putSpan(StrBuf_state* s, StrBuf_putc_t w, CGroup_span text, bool escaped) {
   if (escaped)
      return StrBuf_putesn(s, w, text.start, text.len);

   return StrBuf_putsn(s, w, text.start, text.len);
}

static bool CGroup_putShortApplicationName(StrBuf_state* s, StrBuf_putc_t w, CGroup_span name) {
   if (!name.start || !name.len)
      return true;

   size_t lastDot = name.len;
   while (lastDot && name.start[lastDot - 1] != '.')
      lastDot--;
   if (!lastDot || lastDot == name.len)
      return StrBuf_putsn(s, w, name.start, name.len);

   for (size_t i = 0; i < lastDot; i++)
      if ((i == 0 || name.start[i - 1] == '.') &&
         name.start[i] != '.' && (unsigned char) name.start[i] >= 0x80)
         return StrBuf_putsn(s, w, name.start, name.len);

   for (size_t i = 0; i < lastDot; i++) {
      if (name.start[i] == '.') {
         if (!w(s, '.'))
            return false;
      } else if (i == 0 || name.start[i - 1] == '.') {
         if (!w(s, name.start[i]))
            return false;
      }
   }

   return StrBuf_putsn(s, w, name.start + lastDot, name.len - lastDot);
}

static bool CGroup_putNameToken(StrBuf_state* s, StrBuf_putc_t w, const CGroup_token* token,
   bool* hasName) {
   if (!s || !w || !token || !hasName)
      return false;

   if (!token->emitName)
      return true;

   if (*hasName && !w(s, '/'))
      return false;

   if (!StrBuf_putsz(s, w, token->namePrefix) ||
      (token->shortApplicationName ?
         !CGroup_putShortApplicationName(s, w, token->name) :
         !CGroup_putSpan(s, w, token->name, token->nameEscaped)))
      return false;

   if (token->nameExtra.len &&
      (!w(s, token->nameExtraSeparator) ||
       !StrBuf_putsn(s, w, token->nameExtra.start, token->nameExtra.len)))
      return false;

   if (!StrBuf_putsz(s, w, token->nameSuffix))
      return false;

   *hasName = true;
   return true;
}

static bool CGroup_putContainerToken(StrBuf_state* s, StrBuf_putc_t w, const CGroup_token* token) {
   if (!s || !w || !token)
      return false;

   if (!token->containerPrefix)
      return true;

   if (s->pos && !w(s, '/'))
      return false;

   return StrBuf_putsz(s, w, token->containerPrefix) &&
      CGroup_putSpan(s, w, token->container, token->containerEscaped);
}

static bool CGroup_tokenDuplicatesUser(const CGroup_token* token, CGroup_span userName) {
   if (!token || !token->userService || !userName.len || !token->name.start)
      return false;

   const size_t prefixLen = strlen(str_user_service_prefix);
   if (token->name.len <= prefixLen)
      return false;

   const CGroup_span serviceName = {
      token->name.start + prefixLen,
      token->name.len - prefixLen,
   };
   return CGroup_textEqual(serviceName, userName);
}

static bool CGroup_filterPath_internal(const char* cgroup, StrBuf_state* s, StrBuf_putc_t w,
   bool containersOnly) {
   if (!cgroup || !s || !w)
      return false;

   const size_t cgroupLen = strlen(cgroup);
   const bool absolute = !containersOnly && cgroupLen && cgroup[0] == '/';
   const bool trailingSlash = cgroupLen && cgroup[cgroupLen - 1] == '/';
   CGroup_span userName = { NULL, 0 };
   CGroup_span parentLabel = { NULL, 0 };
   CGroup_token pendingUserRoot = { 0 };
   bool pending = false;
   bool hasName = false;

   if (absolute && !w(s, '/'))
      return false;

   while (*cgroup) {
      while (*cgroup == '/')
         cgroup++;
      if (!*cgroup)
         break;

      const char* labelStart = cgroup;
      const char* nextSlash = String_strchrnul(labelStart, '/');
      const size_t labelLen = nextSlash - labelStart;
      const char* nextLabelStart = nextSlash;
      while (*nextLabelStart == '/')
         nextLabelStart++;
      const char* nextLabelEnd = String_strchrnul(nextLabelStart, '/');
      const size_t nextLabelLen = nextLabelEnd - nextLabelStart;
      const char* afterNextLabel = nextLabelEnd;
      while (*afterNextLabel == '/')
         afterNextLabel++;
      const char* afterNextLabelEnd = String_strchrnul(afterNextLabel, '/');
      const size_t afterNextLabelLen = afterNextLabelEnd - afterNextLabel;

      const CGroup_pathContext path = {
         .label = { labelStart, labelLen },
         .parent = parentLabel,
         .next = { nextLabelStart, nextLabelLen },
         .afterNext = { afterNextLabel, afterNextLabelLen },
      };
      const CGroup_token token = CGroup_classifyToken(&path);

      if (containersOnly) {
         if (!CGroup_putContainerToken(s, w, &token))
            return false;
      } else {
         if (pending) {
            if (!token.userIdentity && !CGroup_putNameToken(s, w, &pendingUserRoot, &hasName))
               return false;
            pending = false;
         }

         /* Delay [U] until the next token can replace it with [U:UID]. */
         if (token.userRoot) {
            pendingUserRoot = token;
            pending = true;
         } else if (!CGroup_tokenDuplicatesUser(&token, userName) &&
            !CGroup_putNameToken(s, w, &token, &hasName)) {
            return false;
         }

         userName = token.userIdentity ? token.name : (CGroup_span) { NULL, 0 };
      }

      if (token.consumed > 1) {
         parentLabel = path.next;
         cgroup = nextLabelEnd;
      } else {
         parentLabel = path.label;
         cgroup = nextSlash;
      }
   }

   if (pending && !CGroup_putNameToken(s, w, &pendingUserRoot, &hasName))
      return false;

   if (!containersOnly && trailingSlash && hasName && !w(s, '/'))
      return false;

   return true;
}

static bool CGroup_filterName_internal(const char* cgroup, StrBuf_state* s, StrBuf_putc_t w) {
   return CGroup_filterPath_internal(cgroup, s, w, false);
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
   return CGroup_filterPath_internal(cgroup, s, w, true);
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

/* PCP joins /proc/PID/cgroup records with semicolons; path semicolons are not separators. */
static bool CGroup_isMembershipRecord(const char* start) {
   const char* end = String_strchrnul(start, ';');
   const char* colon = memchr(start, ':', (size_t)(end - start));
   if (!colon)
      return false;

   bool hierarchyId = colon > start;
   for (const char* p = start; p < colon; p++) {
      if (*p < '0' || *p > '9') {
         hierarchyId = false;
         break;
      }
   }

   if (hierarchyId) {
      const char* controllers = colon + 1;
      colon = memchr(controllers, ':', (size_t)(end - controllers));
      if (!colon)
         return false;
      for (const char* p = controllers; p < colon; p++) {
         if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') ||
               (*p >= '0' && *p <= '9') || *p == '_' || *p == ',' || *p == '-'))
            return false;
      }
   } else {
      for (const char* p = start; p < colon; p++) {
         if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') ||
               (*p >= '0' && *p <= '9') || *p == '_' || *p == ',' || *p == '-'))
            return false;
      }
   }

   return colon + 1 < end && colon[1] == '/';
}

static const char* CGroup_membershipPath(const char* start, const char* end) {
   const char* colon = memchr(start, ':', (size_t)(end - start));
   if (!colon)
      return start;

   bool hierarchyId = colon > start;
   for (const char* p = start; p < colon; p++) {
      if (*p < '0' || *p > '9') {
         hierarchyId = false;
         break;
      }
   }

   if (hierarchyId) {
      const char* controllers = colon + 1;
      colon = memchr(controllers, ':', (size_t)(end - controllers));
      if (!colon)
         return start;
   }

   return colon + 1 < end && colon[1] == '/' ? colon + 1 : start;
}

static bool CGroup_filterMembershipList_internal(const char* memberships, StrBuf_state* s,
   StrBuf_putc_t w, bool containersOnly) {
   if (!memberships || !s || !w)
      return false;

   bool first = true;
   while (*memberships) {
      const char* end = memberships;
      while (*end && !(*end == ';' && CGroup_isMembershipRecord(end + 1)))
         end++;
      const char* path = CGroup_membershipPath(memberships, end);

      const size_t pathLen = (size_t)(end - path);
      if (pathLen) {
         char* pathCopy = xMalloc(pathLen + 1);
         memcpy(pathCopy, path, pathLen);
         pathCopy[pathLen] = '\0';

         char* filtered = containersOnly ?
            CGroup_filterContainer(pathCopy) : CGroup_filterName(pathCopy);
         free(pathCopy);
         if (!filtered)
            return false;

         if ((!first && !w(s, ';')) ||
            !StrBuf_putsn(s, w, filtered, strlen(filtered))) {
            free(filtered);
            return false;
         }

         free(filtered);
         first = false;
      }

      if (!*end)
         break;
      memberships = end + 1;
   }

   return true;
}

char* CGroup_filterMembershipList(const char* memberships, bool containersOnly) {
   StrBuf_state s = {
      .buf = NULL,
      .size = 0,
      .pos = 0,
   };

   if (!CGroup_filterMembershipList_internal(memberships, &s, StrBuf_putc_count, containersOnly))
      return NULL;

   if (!s.pos)
      return xStrdup(containersOnly ? "/" : "");

   s.buf = xCalloc(s.pos + 1, sizeof(char));
   s.size = s.pos;
   s.pos = 0;
   if (!CGroup_filterMembershipList_internal(memberships, &s, StrBuf_putc_write, containersOnly)) {
      free(s.buf);
      return NULL;
   }

   s.buf[s.size] = '\0';
   return s.buf;
}
