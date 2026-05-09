#ifndef HEADER_XUtils
#define HEADER_XUtils
/*
htop - StringUtils.h
(C) 2004-2011 Hisham H. Muhammad
(C) 2020-2023 htop dev team
Released under the GNU GPLv2+, see the COPYING file
in the source distribution for its full text.
*/

// IWYU pragma: no_include "config.h"
#ifndef PACKAGE
// strchrnul() needs _GNU_SOURCE defined, see PR #1337 for details
#error "Must have #include \"config.h\" line at the top of the file that includes these XUtils helper functions"
#endif

#include <dirent.h>
#include <limits.h> // IWYU pragma: keep
#include <stdbool.h>
#include <stddef.h> // IWYU pragma: keep
#include <stdint.h> // IWYU pragma: keep
#include <stdio.h>
#include <stdlib.h> // IWYU pragma: keep
#include <string.h> // IWYU pragma: keep
#include <sys/types.h>

#include "Macros.h"

#ifdef HAVE_STDBIT_H
#include <stdbit.h>
#endif

#if defined(HAVE_ARM_NEON_H) && defined(__ARM_NEON)
// ARM C Language Extensions (ACLE) recommends us to check __ARM_NEON before
// including <arm_neon.h>
#include <arm_neon.h>
#endif


ATTR_NORETURN
void fail(void);

ATTR_RETNONNULL ATTR_MALLOC ATTR_ALLOC_SIZE1(1)
void* xMalloc(size_t size);

ATTR_RETNONNULL ATTR_MALLOC ATTR_ALLOC_SIZE2(1, 2)
void* xMallocArray(size_t nmemb, size_t size);

ATTR_RETNONNULL ATTR_MALLOC ATTR_ALLOC_SIZE2(1, 2)
void* xCalloc(size_t nmemb, size_t size);

ATTR_RETNONNULL ATTR_ALLOC_SIZE1(2)
void* xRealloc(void* ptr, size_t size);

ATTR_RETNONNULL ATTR_ALLOC_SIZE2(2, 3)
void* xReallocArray(void* ptr, size_t nmemb, size_t size);

ATTR_RETNONNULL ATTR_ALLOC_SIZE2(3, 4)
void* xReallocArrayZero(void* ptr, size_t prevmemb, size_t newmemb, size_t size);

/*
 * String_startsWith gives better performance if strlen(match) can be computed
 * at compile time (e.g. when they are immutable string literals). :)
 */
ATTR_NONNULL
static inline bool String_startsWith(const char* s, const char* match) {
   return strncmp(s, match, strlen(match)) == 0;
}

/*
 * Case-insensitive substring search. With multi enabled, s2 may consist of
 * several terms separated by '|'. A match against any non-negated term is
 * sufficient, while a term prefixed with '!' excludes strings containing it.
 * If only negated terms are present, everything not excluded matches.
 */
bool String_contains_i(const char* s1, const char* s2, bool multi);

ATTR_NONNULL
static inline bool String_eq(const char* s1, const char* s2) {
   return strcmp(s1, s2) == 0;
}

static inline bool String_eq_nullable(const char* s1, const char* s2) {
   if (s1 == s2)
      return true;

   if (s1 && s2)
      return String_eq(s1, s2);

   return false;
}

ATTR_NONNULL ATTR_RETNONNULL ATTR_MALLOC
char* String_cat(const char* s1, const char* s2);

ATTR_NONNULL ATTR_RETNONNULL ATTR_MALLOC
char* String_trim(const char* in);

ATTR_NONNULL_N(1) ATTR_RETNONNULL
char** String_split(const char* s, char sep, size_t* n);

ATTR_NONNULL_N(1) ATTR_RETNONNULL
char** String_splitFirst(const char* s, char sep, size_t* n);

void String_freeArray(char** s);

ATTR_NONNULL ATTR_MALLOC
char* String_readLine(FILE* fp);

ATTR_NONNULL ATTR_RETNONNULL
static inline const char* String_strchrnul(const char* s, int c) {
#ifdef HAVE_STRCHRNUL
   return strchrnul(s, c);
#else
   const char* result = strchr(s, c);
   if (result)
      return result;
   return strchr(s, '\0');
#endif
}

/* Always null-terminates dest. Caller must pass a strictly positive size. */
ATTR_NONNULL ATTR_ACCESS3_W(1, 3) ATTR_ACCESS3_R(2, 3)
size_t String_safeStrncpy(char* restrict dest, const char* restrict src, size_t size);

#ifndef HAVE_STRNLEN
size_t strnlen(const char* str, size_t maxLen);
#endif

ATTR_FORMAT(printf, 2, 3) ATTR_NONNULL_N(1, 2)
int xAsprintf(char** strp, const char* fmt, ...);

ATTR_FORMAT(printf, 3, 4) ATTR_NONNULL_N(1, 3) ATTR_ACCESS3_W(1, 2)
int xSnprintf(char* buf, size_t len, const char* fmt, ...);

ATTR_NONNULL ATTR_RETNONNULL ATTR_MALLOC
char* xStrdup(const char* str);

ATTR_NONNULL
void free_and_xStrdup(char** ptr, const char* str);

ATTR_NONNULL ATTR_RETNONNULL ATTR_MALLOC ATTR_ACCESS3_R(1, 2)
char* xStrndup(const char* str, size_t len);

pid_t xWaitpid(pid_t pid, int* wstatus, int options, bool wait_for_exit);

ATTR_NONNULL ATTR_ACCESS3_R(2, 3)
ssize_t full_write(int fd, const void* buf, size_t count);

ATTR_NONNULL
static inline ssize_t full_write_str(int fd, const char* str) {
   return full_write(fd, str, strlen(str));
}

static inline bool Char_isControl(char c) {
   return (unsigned char)c < ' ' || c == '\x7F';
}

static inline bool Char_isC1Control(char c, char next) {
   return (unsigned char)c == 0xC2 && (unsigned char)next >= 0x80 && (unsigned char)next <= 0x9F;
}

/* Replace control characters (C0, DEL, and C1) with a safe substitute. */
ATTR_NONNULL
static inline void String_stripControlChars(char* s) {
   for (; s[0]; s++) {
      if (Char_isControl(s[0])) {
         s[0] = '?';
      } else if (Char_isC1Control(s[0], s[1])) {
         s[0] = s[1] = '?';
         s++;
      }
   }
}

/* Compares floating point values for ordering data entries. In this function,
   NaN is considered "less than" any other floating point value (regardless of
   sign), and two NaNs are considered "equal" regardless of payload. */
int compareRealNumbers(double a, double b);

/* Computes the sum of all positive floating point values in an array.
   NaN values in the array are skipped. The returned sum will always be
   nonnegative. */
ATTR_NONNULL ATTR_ACCESS3_R(1, 2)
double sumPositiveValues(const double* array, size_t count);

/* Counts the number of digits needed to print "n" with a given base.
   If "n" is zero, returns 1. This function expects small numbers to
   appear often, hence it uses a O(log(n)) time algorithm. */
size_t countDigits(size_t n, size_t base);

/* Returns the number of trailing zero bits */
#if defined(HAVE_BUILTIN_CTZ)
static inline unsigned int countTrailingZeros(unsigned int x) {
   return !x ? 32 : __builtin_ctz(x);
}
#else
unsigned int countTrailingZeros(unsigned int x);
#endif

/* Returns the nearest power of two that is not greater than x.
   If x is 0, returns 0. */
#if defined(HAVE_BUILTIN_CLZ)
static inline unsigned int powerOf2Floor(unsigned int x) {
   return !x ? 0 : 1U << ((int)sizeof(x) * CHAR_BIT - 1 - __builtin_clz(x));
}
#elif defined(HAVE_STDC_BIT_FLOOR)
static inline unsigned int powerOf2Floor(unsigned int x) {
   return stdc_bit_floor_ui(x);
}
#else
unsigned int powerOf2Floor(unsigned int x);
#endif

static inline unsigned int popCount8(uint8_t x) {
#if defined(HAVE_ARM_NEON_H) && defined(__ARM_NEON)
   // This is the smallest code possible for 8-bit bit count using ARM NEON.
   // Might be smaller than __builtin_popcount.
   //
   // Initialize the vector register. Set all lanes at once so that the
   // compiler will not emit instruction to zero-initialize other lanes.
   uint8x8_t v = vdup_n_u8(x);
   // Count the number of set bits for each lane (8-bit) in the vector.
   v = vcnt_u8(v);
   // Get lane 0 and discard lanes 1 to 7. (Return type was uint8_t)
   return vget_lane_u8(v, 0);
#elif defined(HAVE_BUILTIN_POPCOUNT) && defined(__POPCNT__)
   // x86 POPCNT instruction. __builtin_popcount translates to it when it is
   // enabled ("-mpopcnt"). (Return type was int)
   return (unsigned int)__builtin_popcount(x);
#else
   // This code is optimized for uint8_t input and 32- or 64-bit processors.
   // Might be smaller than __builtin_popcount (which is tuned for unsigned int
   // input type and not uint8_t).
   uint32_t n = (uint32_t)(x * 0x08040201ULL);
   n = (uint32_t)(((n >> 3) & 0x11111111U) * 0x11111111ULL) >> 28;
   return n;
#endif
}

/* IEC unit prefixes */
static const char unitPrefixes[] = { 'K', 'M', 'G', 'T', 'P', 'E', 'Z', 'Y', 'R', 'Q' };

static inline bool skipEndOfLine(FILE* fp) {
   char buffer[1024];
   while (fgets(buffer, sizeof(buffer), fp)) {
      if (strchr(buffer, '\n')) {
         return true;
      }
   }
   return false;
}

static inline int xDirfd(DIR* dirp) {
   int r = dirfd(dirp);
   assert(r >= 0);
   return r;
}

#endif
