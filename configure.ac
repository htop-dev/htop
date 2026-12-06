#                                               -*- Autoconf -*-
# Process this file with autoconf to produce a configure script.

# ----------------------------------------------------------------------
# Build version string.
# ----------------------------------------------------------------------

m4_define([htop_git_version],
   m4_normalize(m4_esyscmd([git describe --abbrev=7 --dirty --always --tags 2> /dev/null || echo ''])))
m4_define([htop_release_version], [3.6.0-dev])

# ----------------------------------------------------------------------
# Autoconf initialization.
# ----------------------------------------------------------------------

AC_PREREQ([2.69])
AC_INIT([htop], [m4_join([-],m4_defn([htop_release_version]),m4_defn([htop_git_version]))], [htop@groups.io], [], [https://htop.dev/])

AC_CONFIG_SRCDIR([htop.c])
AC_CONFIG_MACRO_DIRS([m4])
AC_CONFIG_AUX_DIR([build-aux])
AC_CONFIG_HEADERS([config.h])

AC_CANONICAL_HOST
AM_INIT_AUTOMAKE([-Wall std-options subdir-objects])

# ----------------------------------------------------------------------


# ----------------------------------------------------------------------
# Checks for platform.
# ----------------------------------------------------------------------

case "$host_os" in
linux*|gnu*)
   my_htop_platform=linux
   AC_DEFINE([HTOP_LINUX], [], [Building for Linux.])
   ;;
freebsd*|kfreebsd*)
   my_htop_platform=freebsd
   AC_DEFINE([HTOP_FREEBSD], [], [Building for FreeBSD.])
   ;;
netbsd*)
   my_htop_platform=netbsd
   AC_DEFINE([HTOP_NETBSD], [], [Building for NetBSD.])
   ;;
openbsd*)
   my_htop_platform=openbsd
   AC_DEFINE([HTOP_OPENBSD], [], [Building for OpenBSD.])
   ;;
dragonfly*)
   my_htop_platform=dragonflybsd
   AC_DEFINE([HTOP_DRAGONFLYBSD], [], [Building for DragonFlyBSD.])
   ;;
darwin*)
   my_htop_platform=darwin
   AC_DEFINE([HTOP_DARWIN], [], [Building for Darwin.])
   ;;
solaris*)
   my_htop_platform=solaris
   AC_DEFINE([HTOP_SOLARIS], [], [Building for Solaris.])
   ;;
*)
   my_htop_platform=unsupported
   AC_DEFINE([HTOP_UNSUPPORTED], [], [Building for an unsupported platform.])
   ;;
esac

# Enable extensions, required by hwloc scripts
AC_USE_SYSTEM_EXTENSIONS

# The header of ncurses exposes wide-character interfaces only if
# _XOPEN_SOURCE_EXTENDED is defined or _XOPEN_SOURCE defined to be
# >= 500. In DragonFly BSD, FreeBSD and OpenBSD, defining
# _XOPEN_SOURCE to any value *hides* interfaces that would be useful
# for htop.
dnl
dnl Note: The "#undef" in AH_VERBATIM will be replaced with "#define"
dnl when config.h is generated.
AH_VERBATIM([_XOPEN_SOURCE_EXTENDED], [
/* Enables XPG4v2 (SUSv1) interfaces if they are not enabled already with _XOPEN_SOURCE */
#ifndef _XOPEN_SOURCE_EXTENDED
#undef _XOPEN_SOURCE_EXTENDED
#endif
])
AC_DEFINE([_XOPEN_SOURCE_EXTENDED], 1)

# Activate some more of the missing global defines
AC_SYS_LARGEFILE

# ----------------------------------------------------------------------


# ----------------------------------------------------------------------
# Checks for compiler.
# ----------------------------------------------------------------------

AC_PROG_CC
AM_PROG_CC_C_O
m4_version_prereq([2.70], [], [AC_PROG_CC_C99])
AS_IF([test "x$ac_cv_prog_cc_c99" = xno], [AC_MSG_ERROR([htop is written in C99. A newer compiler is required.])])
AM_CFLAGS="-std=c99 -pedantic"

# ----------------------------------------------------------------------


# ----------------------------------------------------------------------
# Checks for static build.
# ----------------------------------------------------------------------

AC_ARG_ENABLE(
   [static],
   [AS_HELP_STRING(
      [--enable-static],
      [build a static htop binary @<:@default=no@:>@]
   )],
   [],
   [enable_static=no]
)
case "$enable_static" in
   no)
      ;;
   yes)
      AC_DEFINE([BUILD_STATIC], [1], [Define if building static binary.])
      CFLAGS="$CFLAGS -static"
      LDFLAGS="$LDFLAGS -static"
      ;;
   *)
      AC_MSG_ERROR([bad value '$enable_static' for --enable-static option])
      ;;
esac

# ----------------------------------------------------------------------

# ----------------------------------------------------------------------
# Checks for a PCP-based htop build.  (https://pcp.io)
# ----------------------------------------------------------------------

AC_ARG_ENABLE(
   [pcp],
   [AS_HELP_STRING(
      [--enable-pcp],
      [build a pcp-htop binary @<:@default=no@:>@]
   )],
   [],
   [enable_pcp=no]
)
case "$enable_pcp" in
   no)
      ;;
   yes)
      AC_CHECK_HEADERS(
         [pcp/pmapi.h],
         [my_htop_platform=pcp],
         [AC_MSG_ERROR([cannot find PCP header file])]
      )
      AC_SEARCH_LIBS(
         [pmNewContext],
         [pcp],
         [],
         [AC_MSG_ERROR([cannot find PCP library])]
      )
      AC_DEFINE([HTOP_PCP], [1], [Define if building pcp-htop binary.])
      AC_CONFIG_FILES([pcp-htop.5])
      ;;
   *)
      AC_MSG_ERROR([bad value '$enable_pcp' for --enable-pcp option])
      ;;
esac

# ----------------------------------------------------------------------


# ----------------------------------------------------------------------
# Checks for generic header files.
# ----------------------------------------------------------------------

AC_HEADER_DIRENT
m4_version_prereq(
   [2.70],
   [AC_CHECK_INCLUDES_DEFAULT],
   [AC_HEADER_STDC]
)
AC_CHECK_HEADERS(
   [ \
      stdlib.h \
      string.h \
      strings.h \
      sys/param.h \
      sys/time.h \
      sys/utsname.h \
      unistd.h \
   ],
   [],
   [AC_MSG_ERROR([cannot find required generic header files])]
)

AC_HEADER_MAJOR
dnl glibc 2.25 deprecates 'major' and 'minor' in <sys/types.h> and requires to
dnl include <sys/sysmacros.h>. However the logic in AC_HEADER_MAJOR has not yet
dnl been updated in Autoconf 2.69, so use a workaround:
m4_version_prereq(
   [2.70],
   [],
   [
      if test "x$ac_cv_header_sys_mkdev_h" != xyes; then
         AC_CHECK_HEADER(
            [sys/sysmacros.h],
            [AC_DEFINE(
               [MAJOR_IN_SYSMACROS],
               [1],
               [Define to 1 if 'major', 'minor', and 'makedev' are declared in <sys/sysmacros.h>.]
            )]
         )
      fi
   ]
)

# Optional Section

AC_CHECK_HEADERS([execinfo.h])

if test "$my_htop_platform" = darwin; then
   AC_CHECK_HEADERS([mach/mach_time.h])
   AC_CHECK_TYPES([thread_extended_info_data_t], [], [], [[#include <mach/thread_info.h>]])
   AC_CHECK_MEMBERS([struct vm_statistics64.compressor_page_count], [], [], [[#include <mach/mach_host.h>]])
   AC_CHECK_MEMBERS([struct vm_statistics64.internal_page_count], [], [], [[#include <mach/mach_host.h>]])

   AC_CHECK_DECLS([kIOMainPortDefault], [], [], [[#include <IOKit/IOKitLib.h>]])
fi

# ----------------------------------------------------------------------


# ----------------------------------------------------------------------
# Checks for typedefs, structures, and compiler characteristics.
# ----------------------------------------------------------------------

AC_TYPE_MBSTATE_T
AC_TYPE_MODE_T
AC_TYPE_OFF_T
AC_TYPE_PID_T
AC_TYPE_SIZE_T
AC_TYPE_SSIZE_T
AC_TYPE_UID_T
AC_TYPE_UINT8_T
AC_TYPE_UINT16_T
AC_TYPE_UINT32_T
AC_TYPE_UINT64_T

AC_MSG_CHECKING(for alloc_size)
old_CFLAGS="$CFLAGS"
CFLAGS="$CFLAGS -Wno-error -Werror=attributes"
AC_COMPILE_IFELSE(
   [AC_LANG_SOURCE([[
      /* Attribute supported in GCC 4.3 or later */
      __attribute__((alloc_size(1))) char* my_alloc(int size) { return 0; }
   ]])],
   AC_DEFINE([HAVE_ATTR_ALLOC_SIZE], 1, [The alloc_size attribute is supported.])
   AC_MSG_RESULT(yes),
   AC_MSG_RESULT(no)
)
CFLAGS="$old_CFLAGS"

AC_MSG_CHECKING(for access)
old_CFLAGS="$CFLAGS"
CFLAGS="$CFLAGS -Wno-error -Werror=attributes"
AC_COMPILE_IFELSE(
   [AC_LANG_SOURCE([[
      /* Attribute supported in GCC 10 or later */
      __attribute__((access(read_only, 1, 2))) extern int foo(const char* str, unsigned len);
   ]])],
   AC_DEFINE([HAVE_ATTR_ACCESS], 1, [The access attribute is supported.])
   AC_MSG_RESULT(yes),
   AC_MSG_RESULT(no)
)
CFLAGS="$old_CFLAGS"

AC_MSG_CHECKING(for nonnull)
old_CFLAGS="$CFLAGS"
CFLAGS="$CFLAGS -Wno-error -Werror=attributes"
AC_COMPILE_IFELSE(
   [AC_LANG_SOURCE([[
      /* Attribute supported in GCC 3.3 or later */
      __attribute__((nonnull)) int my_strcmp(const char* a, const char* b);
      __attribute__((nonnull(1))) long my_strtol(const char* str, char** endptr, int base);
   ]])],
   AC_DEFINE([HAVE_ATTR_NONNULL], 1, [The nonnull attribute is supported.])
   AC_MSG_RESULT(yes),
   AC_MSG_RESULT(no)
)
CFLAGS="$old_CFLAGS"

AC_MSG_CHECKING(for returns_nonnull)
old_CFLAGS="$CFLAGS"
CFLAGS="$CFLAGS -Wno-error -Werror=attributes"
AC_COMPILE_IFELSE(
   [AC_LANG_SOURCE([[
      /* Attribute supported in GCC 4.9 or later */
      __attribute__((returns_nonnull)) void* foo(void);
   ]])],
   AC_DEFINE([HAVE_ATTR_RETNONNULL], 1, [The returns_nonnull attribute is supported.])
   AC_MSG_RESULT(yes),
   AC_MSG_RESULT(no)
)
CFLAGS="$old_CFLAGS"

AC_MSG_CHECKING(for NaN support)
dnl Note: AC_RUN_IFELSE does not try compiling the program at all when
dnl $cross_compiling is 'yes'.
AC_LINK_IFELSE(
   [AC_LANG_PROGRAM(
      [[
#include <math.h>
      ]], [[
      double x = NAN;
      /* Both should evaluate to false -> 0 (exit success) */
      return isgreater(x, x) || isgreaterequal(x, x);
      ]]
   )],
   [
      flag_finite_math_only=unknown
      if test "$cross_compiling" = yes; then
         AC_COMPILE_IFELSE(
            [AC_LANG_SOURCE([[
/* __FINITE_MATH_ONLY__ is documented in Clang. */
#if defined(__FINITE_MATH_ONLY__) && __FINITE_MATH_ONLY__
#error "should not enable -ffinite-math-only"
#endif
            ]])],
            [AC_MSG_RESULT([assume yes (cross compiling)])],
            [flag_finite_math_only=yes]
         )
      elif ./conftest$EXEEXT >&AS_MESSAGE_LOG_FD; then
         flag_finite_math_only=no
         AC_MSG_RESULT(yes)
      else
         flag_finite_math_only=yes
      fi
      if test "$flag_finite_math_only" = yes; then
         AC_MSG_RESULT(no)
         AC_MSG_WARN([runtime behavior with NaN is not compliant - some functionality might break; consider using '-fno-finite-math-only'])
      fi
   ],
   [
      AC_MSG_RESULT(no)
      AC_MSG_ERROR([cannot find required macros: NAN, isgreater() and isgreaterequal()])
   ]
)

AC_MSG_CHECKING(for __builtin_ctz)
AC_LINK_IFELSE(
   [AC_LANG_PROGRAM(
      [],
      [[
         /* Supported in GCC 3.4 or later */
         return __builtin_ctz(1U); /* Should be 0 (exit success) */
      ]]
   )],
   AC_DEFINE([HAVE_BUILTIN_CTZ], 1, [Define to 1 if the compiler supports '__builtin_ctz' function.])
   AC_MSG_RESULT(yes),
   AC_MSG_RESULT(no)
)

# ----------------------------------------------------------------------


# ----------------------------------------------------------------------
# Checks for generic library functions.
# ----------------------------------------------------------------------

AC_SEARCH_LIBS([ceil], [m], [], [AC_MSG_ERROR([cannot find required function ceil()])])

if test "$my_htop_platform" = dragonflybsd; then
   AC_SEARCH_LIBS([kvm_open], [kvm], [], [AC_MSG_ERROR([cannot find required function kvm_open()])])
   AC_SEARCH_LIBS([getdevs], [devstat], [], [AC_MSG_ERROR([cannot find required function getdevs()])])
fi

if test "$my_htop_platform" = freebsd; then
   if test "$enable_static" = yes; then
      AC_SEARCH_LIBS([elf_version], [elf], [], [AC_MSG_ERROR([cannot find required function elf_version()])])
   fi
   AC_SEARCH_LIBS([kvm_open], [kvm], [], [AC_MSG_ERROR([cannot find required function kvm_open()])])
   AC_SEARCH_LIBS([devstat_checkversion], [devstat], [], [AC_MSG_ERROR([cannot find required function devstat_checkversion()])])
fi

if test "$my_htop_platform" = linux; then
   if test "$enable_static" != yes; then
      AC_SEARCH_LIBS([dlopen], [dl dld], [], [AC_MSG_ERROR([cannot find required function dlopen()])])
   fi
fi

if test "$my_htop_platform" = netbsd; then
   AC_SEARCH_LIBS([kvm_open], [kvm], [], [AC_MSG_ERROR([cannot find required function kvm_open()])])
   AC_SEARCH_LIBS([prop_dictionary_get], [prop], [], [AC_MSG_ERROR([cannot find required function prop_dictionary_get()])])
fi

if test "$my_htop_platform" = openbsd; then
   AC_SEARCH_LIBS([kvm_open], [kvm], [], [AC_MSG_ERROR([cannot find required function kvm_open()])])
fi

if test "$my_htop_platform" = solaris; then
   AC_SEARCH_LIBS([kstat_open], [kstat], [], [AC_MSG_ERROR([cannot find required function kstat_open()])])
   AC_SEARCH_LIBS([Pgrab_error], [proc], [], [AC_MSG_ERROR([cannot find required function Pgrab_error()])])
   AC_SEARCH_LIBS([free], [malloc], [], [AC_MSG_ERROR([cannot find required function free()])])
fi

# Optional Section

AC_SEARCH_LIBS([clock_gettime], [rt])

AC_CHECK_FUNCS([ \
   dladdr \
   faccessat \
   fstatat \
   host_get_clock_service \
   memfd_create \
   openat \
   readlinkat \
   sched_getscheduler \
   sched_setscheduler \
   strnlen \
])

# strchrnul is available in macOS since 15.4, but the user may specify an older
# macOS version ('-mmacos-version-min') to build for. We need to ensure it is
# actually exposed in the header.
htop_save_CFLAGS=$CFLAGS
CFLAGS="$CFLAGS -Werror"

AC_MSG_CHECKING([for strchrnul])
AC_LINK_IFELSE(
   [AC_LANG_PROGRAM(
      [[
#include <string.h>
      ]], [[
      static char ch;
      char* ptr = strchrnul(&ch, 0);
      return ptr != &ch; /* Should be 0 (exit success) */
      ]]
   )],
   AC_DEFINE([HAVE_STRCHRNUL], [1], [Define to 1 if you have the 'strchrnul' function.])
   AC_MSG_RESULT(yes),
   AC_MSG_RESULT(no)
)

CFLAGS=$htop_save_CFLAGS

if test "$my_htop_platform" = darwin; then
   AC_CHECK_FUNCS([mach_timebase_info])

   AC_CHECK_FUNCS(
      [host_statistics64],
      [AC_CHECK_TYPES([struct vm_statistics64], [], [], [[#include <mach/vm_statistics.h>]])],
      []
   )
fi

if test "$my_htop_platform" = pcp; then
   AC_CHECK_FUNCS([pmLookupDescs pmtimespecToReal pmtimevalTotimespec])
fi

if test "$my_htop_platform" = linux && test "x$enable_static" = xyes; then
   AC_CHECK_LIB([systemd], [sd_bus_open_system], [], [], [-lcap])
fi

# ----------------------------------------------------------------------


# ----------------------------------------------------------------------
# Checks for cross-platform features and flags.
# ----------------------------------------------------------------------

dnl PKG_PROG_PKG_CONFIG initializes $PKG_CONFIG and related variables.
dnl If the macro is not called, some pkg-config checks might be skipped
dnl and $PKG_CONFIG might be unset.
m4_ifdef(
   [PKG_PROG_PKG_CONFIG],
   [
      PKG_PROG_PKG_CONFIG()
      pkg_m4_included=1 # Makefile might grep this keyword. Don't remove.
   ], [
      m4_warn(
         [syntax],
         [pkg.m4 is absent or older than version 0.16; this 'configure' would have incomplete pkg-config support]
      )
   ]
)

AC_ARG_ENABLE(
   [unicode],
   [AS_HELP_STRING(
      [--enable-unicode],
      [enable Unicode support @<:@default=yes@:>@]
   )],
   [],
   [enable_unicode=yes]
)

AC_ARG_VAR([CURSES_CFLAGS], [C compiler flags for curses; this overrides auto detected values])
AC_ARG_VAR([CURSES_LIBS], [linker flags for curses; this overrides auto detected values])

curses_pkg_names="ncurses6 ncurses5 ncurses ncursest6 ncursest5 ncursest curses"
if test "x$enable_unicode" = xyes; then
   curses_pkg_names="ncursesw6 ncursesw5 ncursesw ncursestw6 ncursestw5 ncursestw $curses_pkg_names"
fi

AC_ARG_WITH(
   [curses],
   [AS_HELP_STRING(
      [--with-curses=NAME],
      [select curses package NAME to link with; e.g. ncursesw6]
   )],
   [],
   [with_curses=check]
)
case $with_curses in
check|yes)
   : # No-op. Use default list.
   ;;
no)
   AC_MSG_ERROR([bad value '$with_curses' for --with-curses option])
   ;;
*)
   if test "x${CURSES_CFLAGS+y}${CURSES_LIBS+y}" = xyy; then
      AC_MSG_WARN([ignoring --with-curses value due to override])
   fi
   curses_pkg_names=`echo "x$with_curses" | sed 's/^x\(lib\)\{0,1\}//'`
   ;;
esac

# $1: C preprocessor and compiler flags for curses library
# $2: linker flags for curses library
htop_check_curses_capability () {
   htop_curses_cflags=${CURSES_CFLAGS-"$1"}
   htop_curses_libs=${CURSES_LIBS-"$2"}

   echo "curses cflags${CURSES_CFLAGS+ (override)}: $htop_curses_cflags" >&AS_MESSAGE_LOG_FD
   echo "curses libs${CURSES_LIBS+ (override)}: $htop_curses_libs" >&AS_MESSAGE_LOG_FD

   htop_msg_linker_flags=$htop_curses_libs
   if test "`echo x $htop_msg_linker_flags`" = x; then
      htop_msg_linker_flags="(no linker flags)"
   fi

   htop_curses_status=0 # 0 for success; nonzero for failure

   htop_save_CFLAGS=$CFLAGS
   htop_save_LIBS=$LIBS
   CFLAGS="$AM_CFLAGS $htop_curses_cflags $CFLAGS"
   LIBS="$htop_curses_libs $LIBS"

   # At this point we have not checked the name of curses header, so
   # use forward declaration for the linking tests below.

   # htop uses keypad(), but for ncurses implementation, the symbol is
   # in "-ltinfo" and not "-lncurses".
   # Check "-ltinfo" symbols first, as libncurses might require
   # explicit "-ltinfo" to link (for internal dependency).
   AC_MSG_CHECKING([for keypad in $htop_msg_linker_flags])
   AC_LINK_IFELSE(
      [AC_LANG_PROGRAM(
         [[
/* int keypad(WINDOW* win, bool enable); */
int keypad(void* win, int enable);
         ]], [[
         static char dummy;
         keypad((void*)&dummy, 0);
         ]]
      )],
      [AC_MSG_RESULT(yes)],
      [
         AC_MSG_RESULT(no)
         htop_curses_status=1
      ]
   )

   # htop calls refresh(), which might be implemented as a macro.
   # It is more reliable to test linking with doupdate(), which
   # refresh() would call internally.
   if test "$htop_curses_status" -eq 0; then
      AC_MSG_CHECKING([for doupdate in $htop_msg_linker_flags])
      AC_LINK_IFELSE(
         [AC_LANG_PROGRAM(
            [[
int doupdate(void);
            ]], [[
            doupdate();
            ]]
         )],
         [
            AC_MSG_RESULT(yes)
            htop_curses_capability=nonwide
         ],
         [
            AC_MSG_RESULT(no)
            htop_curses_status=1
         ]
      )
   fi

   # htop calls mvadd_wchnstr(), which might be implemented as a macro.
   # It is more reliable to test linking with wadd_wchnstr().
   if test "x$htop_curses_status$enable_unicode" = x0yes; then
      AC_MSG_CHECKING([for wadd_wchnstr in $htop_msg_linker_flags])
      AC_LINK_IFELSE(
         [AC_LANG_PROGRAM(
            [[
/* int wadd_wchnstr(WINDOW* win, const cchar_t* wchstr, int n); */
int wadd_wchnstr(void* win, const void* wchstr, int n);
            ]], [[
            static char dummy1;
            static char dummy2;
            wadd_wchnstr((void*)&dummy1, (void*)&dummy2, 0);
            ]]
         )],
         [
            AC_MSG_RESULT(yes)
            htop_curses_capability=wide
         ],
         [
            AC_MSG_RESULT(no)
            htop_curses_status=1
         ]
      )
   fi

   if test "$htop_curses_status" -eq 0; then
      AM_CFLAGS="$AM_CFLAGS $htop_curses_cflags"
      if test "$htop_curses_capability" = wide; then
         AC_DEFINE([HAVE_LIBNCURSESW], 1, [libncursesw is present])
      else
         AC_DEFINE([HAVE_LIBNCURSES], 1, [libcurses is present])
      fi
   else
      LIBS=$htop_save_LIBS
   fi
   CFLAGS=$htop_save_CFLAGS
   return "$htop_curses_status"
} # htop_check_curses_capability

htop_curses_capability=none

if test "x${CURSES_CFLAGS+y}${CURSES_LIBS+y}" = xyy; then
   curses_pkg_names=""
   htop_check_curses_capability "$CURSES_CFLAGS" "$CURSES_LIBS"
fi

# Prioritize $PKG_CONFIG over ncurses*-config, as users might need to
# cross-compile htop.
if test "x$PKG_CONFIG" != x; then
   pkg_config_static_flag=""
   if test "$enable_static" = yes; then
      pkg_config_static_flag=--static
   fi

   for curses_name in $curses_pkg_names; do
      echo retrieving $curses_name information through $PKG_CONFIG >&AS_MESSAGE_LOG_FD
      $PKG_CONFIG --exists --print-errors $curses_name >&AS_MESSAGE_LOG_FD 2>&AS_MESSAGE_LOG_FD || continue

      : # Resets "$?" to 0
      htop_config_cflags=`$PKG_CONFIG --cflags $pkg_config_static_flag $curses_name 2>/dev/null` || continue
      : # Resets "$?" to 0
      htop_config_libs=`$PKG_CONFIG --libs $pkg_config_static_flag $curses_name 2>/dev/null` || continue

      AC_MSG_RESULT([found $curses_name information through $PKG_CONFIG])

      if htop_check_curses_capability "$htop_config_cflags" "$htop_config_libs"; then
         break
      fi
   done
fi

case ${htop_curses_capability}-$enable_unicode in
none-*|nonwide-yes)
   for curses_name in $curses_pkg_names; do
      echo retrieving $curses_name information through ${curses_name}-config >&AS_MESSAGE_LOG_FD

      ${curses_name}-config --cflags >/dev/null 2>&AS_MESSAGE_LOG_FD || continue

      : # Resets "$?" to 0
      htop_config_cflags=`${curses_name}-config --cflags 2>/dev/null` || continue
      : # Resets "$?" to 0
      htop_config_libs=`${curses_name}-config --libs 2>/dev/null` || continue

      AC_MSG_RESULT([found $curses_name information through ${curses_name}-config])

      if htop_check_curses_capability "$htop_config_cflags" "$htop_config_libs"; then
         break
      fi
   done
   ;;
esac

case ${htop_curses_capability}-$enable_unicode in
none-*|nonwide-yes)
   if test "x$PKG_CONFIG" = x; then (
      # Friendly warning to advise user to install pkg-config.
      # The local variables get discarded when done.
      list=""
      echo "" >conftest.c
      if test "$cross_compiling" != yes; then
         # "-print-multi-directory" supported in GCC 3.0 or later
         name=""
         if $CC $CPPFLAGS $CFLAGS -print-multi-directory -E conftest.c >/dev/null 2>&1; then
            name=`$CC $CPPFLAGS $CFLAGS -print-multi-directory -E conftest.c 2>/dev/null |
               sed '/^ *#/ d; s/^\.$//; q'`
         fi
         list="/usr/lib${name}/pkgconfig $list"
         case $host_os in
         darwin*)
            list="/opt/homebrew/Library/Homebrew/os/mac/pkgconfig $list"
            ;;
         freebsd*)
            list="/usr/libdata/pkgconfig $list"
            ;;
         netbsd*)
            list="/usr/pkg/lib/pkgconfig $list"
            ;;
         esac
      fi
      if test "x$host_alias" != x; then
         list="/usr/lib/${host_alias}/pkgconfig $list"
      fi
      # "-print-multiarch" supported in GCC 4.6 or later
      if $CC $CPPFLAGS $CFLAGS -print-multiarch -E conftest.c >/dev/null 2>&1; then
         name=`$CC $CPPFLAGS $CFLAGS -print-multiarch -E conftest.c 2>/dev/null |
            sed '/^ *#/ d; q'`
         if test "x$name" != x; then
            list="/usr/lib/${name}/pkgconfig $list"
         fi
      fi
      rm -f conftest.*

      for d in $list; do
         result=`find "$d" -name '*curses*.pc' 2>/dev/null | sed '1 q'`
         if test "x$result" != x; then
            echo detected a .pc file: "$result" >&AS_MESSAGE_LOG_FD
            AC_MSG_WARN([your system supports pkg-config; installing pkg-config is recommended before configuring htop])
            m4_ifdef(
               [PKG_PROG_PKG_CONFIG],
               [],
               [AC_MSG_WARN([this configure script would also need to be regenerated])]
            )
            break
         fi
      done
   ) fi

   # OpenBSD and Solaris are known to not provide '*curses*.pc' files.
   AC_MSG_RESULT([no curses information found through '*-config' utilities; will guess the linker flags])
   for curses_name in $curses_pkg_names; do
      if htop_check_curses_capability "" "-l$curses_name"; then
         break
      fi
      # For ncurses implementation, an extra terminfo library might be
      # needed. Guess the terminfo library name based on the ncurses
      # library file name (e.g. "-ltinfow" for "-lncursesw"), before
      # trying the "-ltinfo" name.
      tinfo_name=`echo x$curses_name | sed 's/^xncurses/tinfo/p; d'`
      case x$tinfo_name in
      x|xtinfo)
         ;;
      *)
         if htop_check_curses_capability "" "-l$curses_name -l$tinfo_name"; then
            break
         fi
         ;;
      esac
      if htop_check_curses_capability "" "-l$curses_name -ltinfo"; then
         break
      fi
   done
   ;;
esac

case ${htop_curses_capability}-$enable_unicode in
nonwide-yes)
   AC_MSG_ERROR([cannot find required ncursesw library; you may want to use --disable-unicode])
   ;;
none-*)
   AC_MSG_ERROR([cannot find required curses/ncurses library])
   ;;
esac

htop_save_CFLAGS=$CFLAGS
CFLAGS="$AM_CFLAGS $CFLAGS"

have_curses_header=no
have_term_header=no

if test "x$enable_unicode" = xyes; then
   AC_CHECK_HEADERS(
      [ \
         ncursesw/curses.h \
         ncurses/ncurses.h \
         ncurses/curses.h \
         ncurses.h \
      ], [
         have_curses_header=yes
         break
      ]
   )
   AC_CHECK_HEADERS(
      [ \
         ncursesw/term.h \
         ncurses/term.h \
         term.h \
      ], [
         have_term_header=yes
         break
      ]
   )
else
   AC_CHECK_HEADERS(
      [ \
         curses.h \
         ncurses/curses.h \
         ncurses/ncurses.h \
         ncurses.h \
      ], [
         have_curses_header=yes
         break
      ]
   )
   AC_CHECK_HEADERS(
      [ \
         ncurses/term.h \
         term.h \
      ], [
         have_term_header=yes
         break
      ]
   )
fi

if test "$have_curses_header" = no; then
   AC_MSG_ERROR([cannot find required curses header file])
elif test "$have_term_header" = no; then
   AC_MSG_ERROR([cannot find required term header file])
fi

CFLAGS="-I$srcdir $CFLAGS"

# Check for things that might be macros.
# "stdscr" is a macro in ncursest (reentrant version of ncurses).
AC_MSG_CHECKING([whether the curses header works])
AC_LINK_IFELSE(
   [AC_LANG_PROGRAM(
      [[
/* Checks if the "bool" definition in curses is ISO C compatible */
#include <stdbool.h>

#include "ProvideCurses.h"
      ]], [[
      keypad(stdscr, false);

      refresh();

#if defined(HAVE_LIBNCURSESW)
      {
         static cchar_t dummy;
         mvadd_wchnstr(0, 0, &dummy, 0);
      }
#endif
      ]]
   )],
   [AC_MSG_RESULT(yes)],
   [
      AC_MSG_RESULT(no)
      AC_MSG_FAILURE([there are problems with the curses header])
   ]
)

CFLAGS=$htop_save_CFLAGS

if test "$enable_static" = yes; then
   AC_SEARCH_LIBS([Gpm_GetEvent], [gpm])
fi
if test "$my_htop_platform" = "solaris"; then
   # On OmniOS /usr/include/sys/regset.h redefines ERR to 13 - \r, breaking the Enter key.
   # Since ncurses macros use the ERR macro, we cannot use another name.
   AC_DEFINE([ERR], [(-1)], [Predefine ncurses macro.])
fi
AC_CHECK_FUNCS([set_escdelay])
AC_CHECK_FUNCS([getmouse])
AC_DEFINE([NCURSES_ENABLE_STDBOOL_H], [1], [Define to enable stdbool.h in ncurses])


AC_ARG_ENABLE(
   [affinity],
   [AS_HELP_STRING(
      [--enable-affinity],
      [enable sched_setaffinity and sched_getaffinity for affinity support, conflicts with hwloc @<:@default=check@:>@]
   )],
   [],
   [enable_affinity=check]
)
if test "x$enable_affinity" = xcheck; then
   if test "x$enable_hwloc" = xyes; then
      enable_affinity=no
   else
      AC_MSG_CHECKING([for usable sched_setaffinity])
      AC_RUN_IFELSE(
         [AC_LANG_PROGRAM(
            [[
               #include <sched.h>
               #include <errno.h>
               static cpu_set_t cpuset;
            ]], [[
               CPU_ZERO(&cpuset);
               sched_setaffinity(0, sizeof(cpu_set_t), &cpuset);
               if (errno == ENOSYS) return 1;
            ]]
         )],
         [
            enable_affinity=yes
            AC_MSG_RESULT([yes])
         ],
         [
            enable_affinity=no
            AC_MSG_RESULT([no])
         ],
         [AC_MSG_RESULT([assume yes (cross compiling)])]
      )
   fi
fi
if test "x$enable_affinity" = xyes; then
   if test "x$enable_hwloc" = xyes; then
      AC_MSG_ERROR([--enable-hwloc and --enable-affinity are mutual exclusive. Specify at most one of them.])
   fi
   AC_DEFINE([HAVE_AFFINITY], [1], [Define if sched_setaffinity and sched_getaffinity are to be used.])
fi


dnl HTOP_PKG_CHECK_MODULES(VARIABLE-PREFIX, MODULES [, ACTION-IF-FOUND [, ACTION-IF-NOT-FOUND]])
dnl This macro is a wrapper of PKG_CHECK_MODULES, which checks if
dnl MODULES exist, and then sets VARIABLE-PREFIX_CFLAGS and
dnl VARIABLE-PREFIX_LIBS from pkg-config --cflags and --libs output
dnl respectively, and then runs ACTION-IF-FOUND. If pkg.m4 is absent or
dnl pkg-config MODULES don't exist, this instead runs
dnl ACTION-IF-NOT-FOUND. ACTION-IF-NOT-FOUND defaults to printing an
dnl error message and exiting.
AC_DEFUN([HTOP_PKG_CHECK_MODULES],
   [m4_ifdef(
      [PKG_PROG_PKG_CONFIG],
      [PKG_CHECK_MODULES([$1], [$2], [$3], [$4])],
      [m4_default(
         [$4],
         [AC_MSG_ERROR([pkg.m4 required to check for pkg-config modules '$2'; please regenerate configure script])]
      )]
   )]
)

# $1: Header file name
# $2: List of directories to search, separated by spaces
# $3: Additional include directives
htop_search_header_dir () {
   htop_header_search_status=1 # 0 for success; nonzero for failure

   htop_save_CPPFLAGS=$CPPFLAGS

   AC_MSG_CHECKING([the include directory of $1])
   for htop_header_dir in "" $2 ; do
      htop_msg_header_dir="(default directories)"
      if test "x$htop_header_dir" != x; then
         htop_msg_header_dir=$htop_header_dir
         htop_header_dir=" -I$htop_header_dir"
      fi
      CPPFLAGS="$AM_CPPFLAGS$htop_header_dir $htop_save_CPPFLAGS"
      AC_COMPILE_IFELSE(
         [AC_LANG_SOURCE([[
$3
#include <$1>
         ]])],
         [
            AM_CPPFLAGS="$AM_CPPFLAGS$htop_header_dir"
            htop_header_search_status=0
            break
         ],
         [htop_msg_header_dir="(not found)"]
      )
   done
   AC_MSG_RESULT([$htop_msg_header_dir])

   CPPFLAGS=$htop_save_CPPFLAGS
   return "$htop_header_search_status"
} # htop_search_header_dir

AC_ARG_ENABLE(
   [backtrace],
   [AS_HELP_STRING(
      [--enable-backtrace=BACKEND],
      [enable showing backtraces of a processes; available backends: unwind-ptrace @<:@default=no@:>@]
   )],
   [],
   [enable_backtrace=no]
)

backtrace_backend_found=no
have_libunwind_ptrace=no
case $enable_backtrace in
   check|yes)
      have_libunwind_ptrace=check
      ;;
   unwind-ptrace|libunwind-ptrace)
      have_libunwind_ptrace=check
      enable_backtrace=unwind-ptrace
      ;;
esac

AC_ARG_WITH(
   [libunwind],
   [AS_HELP_STRING(
      [--with-libunwind],
      [use libunwind for printing local backtrace @<:@default=check@:>@]
   )],
   [],
   [
      with_libunwind=${enable_unwind-'check'}
      if test "x${enable_unwind+y}" = xy; then
         AC_MSG_WARN([--enable-unwind is deprecated; use --with-libunwind instead])
      fi
   ]
)

default_libunwind_libs='-lunwind'
case $with_libunwind in
   no)
      ;;
   check|yes)
      libunwind_ptrace_name=''
      if test "$have_libunwind_ptrace" != no; then
         libunwind_ptrace_name='libunwind-ptrace '
      fi

      while :; do
         HTOP_PKG_CHECK_MODULES(
            [LIBUNWIND],
            [${libunwind_ptrace_name}libunwind],
            [
               if test "$have_libunwind_ptrace" != no; then
                  enable_backtrace=unwind-ptrace
               fi
               break
            ], [
               test "x$libunwind_ptrace_name" != x || break
               libunwind_ptrace_name=''
            ]
         )
      done

      if test "x${LIBUNWIND_LIBS+y}" = x; then
         if test "$enable_static" = yes; then
            AC_CHECK_LIB(
               [lzma],
               [lzma_index_buffer_decode],
               [default_libunwind_libs='-lunwind -llzma']
            )
         fi

         if test "$have_libunwind_ptrace" != no; then
            AC_CHECK_LIB(
               [unwind-ptrace],
               [_UPT_create],
               [:],
               [have_libunwind_ptrace=no],
               [-lunwind-generic $default_libunwind_libs]
            )
         fi
      fi

      htop_save_CFLAGS=$CFLAGS
      CFLAGS="$AM_CFLAGS $LIBUNWIND_CFLAGS $CFLAGS"

      # Debian installs LLVM libunwind headers in the non-standard
      # "/usr/include/libunwind" directory.
      # (Package name: "libunwind-${llvm_version}-dev")
      # libunwind (HP) headers can be found in the default include
      # directories in Debian. (Package name: "libunwind-dev")
      if htop_search_header_dir libunwind.h "/usr/include/libunwind"; then
         AC_DEFINE([HAVE_LIBUNWIND_H], 1, [Define to 1 if you have the <libunwind.h> header file.])
         if test "$have_libunwind_ptrace" != no; then
            AC_CHECK_HEADER(
               [libunwind-ptrace.h],
               [:],
               [have_libunwind_ptrace=no]
            )
         fi
      elif test "$with_libunwind" = yes; then
         AC_MSG_ERROR([cannot find required header file libunwind.h])
      else
         with_libunwind=no
         have_libunwind_ptrace=no
      fi

      CFLAGS=$htop_save_CFLAGS
      ;;
   *)
      AC_MSG_ERROR([bad value '$with_libunwind' for --with-libunwind])
      ;;
esac

if test "$with_libunwind" != no; then
   if test "x${LIBUNWIND_LIBS+y}" = x; then
      if test "$have_libunwind_ptrace" != no; then
         default_libunwind_libs="-lunwind-ptrace -lunwind-generic $default_libunwind_libs"
      fi
      LIBUNWIND_LIBS=$default_libunwind_libs
   fi

   htop_save_CPPFLAGS=$CPPFLAGS
   htop_save_CFLAGS=$CFLAGS
   htop_save_LIBS=$LIBS
   CPPFLAGS="$AM_CPPFLAGS $CPPFLAGS"
   CFLAGS="$AM_CFLAGS $LIBUNWIND_CFLAGS $CFLAGS"
   LIBS="$LIBUNWIND_LIBS $LIBS"

   # Almost all unw_*() functions are defined as macros in HP's
   # implementation of libunwind (Mosberger et al.).
   # Define UNW_LOCAL_ONLY to avoid unnecessary dependency on
   # "-lunwind-generic" when linking.
   AC_MSG_CHECKING([whether $LIBUNWIND_LIBS supports local unwinding])
   AC_LINK_IFELSE(
      [AC_LANG_PROGRAM(
         [[
#define UNW_LOCAL_ONLY
#include <libunwind.h>
         ]], [[
         /* If libunwind is built with remote unwinding only,
            unw_init_local() will be a dummy function that returns
            -UNW_EINVAL when called. */
         unw_context_t context;
         int ret = unw_getcontext(&context);
         if (!ret) {
            unw_cursor_t cursor;
            ret = unw_init_local(&cursor, &context);
         }
         return (ret <= 0 && ret > -126 ? -ret : 1);
         ]]
      )],
      [
         libunwind_local_support=unknown
         if test "$cross_compiling" = yes; then
            AC_COMPILE_IFELSE(
               [AC_LANG_SOURCE([[
#include <libunwind.h>
#ifdef UNW_REMOTE_ONLY
#error "local unwinding not supported"
#endif
               ]])],
               [AC_MSG_RESULT([assume yes (cross compiling)])],
               [libunwind_local_support=no]
            )
         elif ./conftest$EXEEXT >&AS_MESSAGE_LOG_FD; then
            libunwind_local_support=yes
            AC_MSG_RESULT([yes])
         else
            libunwind_local_support=no
         fi
         if test "$libunwind_local_support" = no; then
            AC_MSG_RESULT([no])
            if test "$with_libunwind" = yes; then
               AC_MSG_WARN([this build of libunwind might not support local unwinding])
            else
               with_libunwind=no
               have_libunwind_ptrace=no
            fi
         fi
      ],
      [
         AC_MSG_RESULT([no])
         if test "$with_libunwind" = yes; then
            AC_MSG_FAILURE([cannot link with libunwind])
         fi
         with_libunwind=no
         have_libunwind_ptrace=no
      ]
   )

   AC_MSG_CHECKING([for unw_get_elf_filename in $LIBUNWIND_LIBS])
   AC_LINK_IFELSE(
      [AC_LANG_PROGRAM(
         [[
#define UNW_LOCAL_ONLY
#include <libunwind.h>
         ]], [[
            static unw_cursor_t cursor;
            /* Requires libunwind (HP implementation) 1.8 or later.
               First argument must be non-null. */
            unw_get_elf_filename(&cursor, (char*)0, (size_t)0, (unw_word_t*)0);
         ]]
      )], [
         AC_DEFINE([HAVE_LIBUNWIND_ELF_FILENAME], [1], [Define if libunwind has unw_get_elf_filename])
         AC_MSG_RESULT(yes)
      ], [
         AC_MSG_RESULT(no)
         AC_MSG_WARN([showing filenames in backtrace screen requires libunwind 1.8 or later])
      ]
   )

   if test "$have_libunwind_ptrace" != no && test "x$ac_cv_lib_unwind_ptrace__UPT_create" != xyes; then
      dnl Expect LIBS to contain "-lunwind-ptrace" at this point.
      dnl Therefore call AC_CHECK_FUNC and not AC_CHECK_LIB.
      AC_CHECK_FUNC([_UPT_create], [], [have_libunwind_ptrace=no])
   fi

   CPPFLAGS=$htop_save_CPPFLAGS
   CFLAGS=$htop_save_CFLAGS
   LIBS=$htop_save_LIBS
fi

if test "$with_libunwind" != no; then
   AM_CFLAGS="$AM_CFLAGS $LIBUNWIND_CFLAGS"
   LIBS="$LIBUNWIND_LIBS $LIBS"
   with_libunwind=yes
   AC_DEFINE([HAVE_LOCAL_UNWIND], 1, [Define to 1 if local unwinding is enabled.])
   if test "$have_libunwind_ptrace" != no; then
      have_libunwind_ptrace=yes
      backtrace_backend_found=yes
      enable_backtrace=unwind-ptrace
      AC_DEFINE([HAVE_LIBUNWIND_PTRACE], 1, [Define to 1 if libunwind-ptrace is present])
   fi
else
   if test "x$enable_backtrace" = xunwind-ptrace; then
      AC_MSG_ERROR([requires --with-libunwind for --enable-backtrace=unwind-ptrace])
   fi

   # Fall back to backtrace(3) and add -lexecinfo if needed
   AC_SEARCH_LIBS([backtrace], [execinfo])

   AC_MSG_CHECKING([the return type of backtrace])
   AC_COMPILE_IFELSE(
      [AC_LANG_SOURCE([[
#ifndef BACKTRACE_RETURN_TYPE
#error "BACKTRACE_RETURN_TYPE not defined"
#endif
      ]])],
      [AC_MSG_RESULT([user defined])],
      [
         htop_save_CFLAGS=$CFLAGS
         CFLAGS="$AM_CFLAGS $CFLAGS -Werror"

         # Use 'typeof' if supported. Otherwise guess types from larger bit width
         # to smaller.
         # 'size_t' is used in FreeBSD, NetBSD and OpenBSD.
         # 'int' is used in Linux (with glibc) and macOS.
         # See also: Gnulib documentation of 'backtrace'
         # (https://www.gnu.org/software/gnulib/manual/html_node/backtrace.html).
         # GCC (< 15) had a bug that warns on a non-null pointer in 'typeof'.
         # Workaround by passing an address of 1 instead.
         for backtrace_return_type in \
            "typeof(backtrace((void**)1, 0))" \
            "__typeof__(backtrace((void**)1, 0))" \
            "__typeof(backtrace((void**)1, 0))" \
            size_t \
            int \
         ; do
            AC_LINK_IFELSE(
               [AC_LANG_PROGRAM(
                  [[
#include <execinfo.h>
#include <stddef.h> /* For size_t */

#define BACKTRACE_RETURN_TYPE $backtrace_return_type
/* Assume the second argument of backtrace_symbols() uses the same type
   as the return type of backtrace(). */
char** (*fn)(void* const*, BACKTRACE_RETURN_TYPE) = backtrace_symbols;
                  ]], [[
               static void* addr;
               BACKTRACE_RETURN_TYPE nptrs = backtrace(&addr, 1);
               (void)nptrs;
                  ]]
               )],
               [
                  AC_DEFINE_UNQUOTED([BACKTRACE_RETURN_TYPE], [$backtrace_return_type], [Defined to the return type of the 'backtrace' function.])
                  break
               ],
               [backtrace_return_type=""]
            )
         done

         backtrace_return_type_msg=`echo "x$backtrace_return_type" | sed '
            s/^x *//
            s/^$/not available/
            s/^\(_*typeof_*\) *( *backtrace( *( *void *\* *\* *) *1 *, *0 *) *) *$/automatic (using \1)/'`
         AC_MSG_RESULT([$backtrace_return_type_msg])

         CFLAGS=$htop_save_CFLAGS
      ]
   )
fi

case $enable_backtrace in
   no|check)
      enable_backtrace=no
      ;;
   yes)
      AC_MSG_ERROR([did not find any backend for --enable-backtrace])
      ;;
   *)
      if test "$backtrace_backend_found" = no; then
         AC_MSG_ERROR([backend '$enable_backtrace' for --enable-backtrace is not supported or not found])
      fi
      AC_DEFINE([HAVE_BACKTRACE_SCREEN], [1], [Define if the backtrace feature is enabled])
      ;;
esac
AM_CONDITIONAL([HAVE_BACKTRACE_SCREEN], [test "$enable_backtrace" != no])

AC_ARG_ENABLE(
   [demangling],
   [AS_HELP_STRING(
      [--enable-demangling=BACKEND],
      [enable demangling support for backtraces; available backends: libiberty libdemangle @<:@default=check@:>@]
   )],
   [],
   [enable_demangling=check]
)

demangling_backend_found=no
have_libiberty=no
have_libdemangle=no
case $enable_demangling in
   check|yes)
      have_libiberty=check
      have_libdemangle=check
      ;;
   libiberty|iberty|liberty)
      have_libiberty=check
      enable_demangling=libiberty
      ;;
   libdemangle)
      have_libdemangle=check
      ;;
esac

demangle_header_paths=''

if test "$have_libiberty" != no; then
   AC_CHECK_LIB(
      [iberty],
      [cplus_demangle],
      [demangle_header_paths="/usr/local/include/libiberty /usr/include/libiberty"],
      [have_libiberty=no]
   )
fi
if test "$have_libdemangle" != no; then
   AC_CHECK_LIB([demangle], [cplus_demangle], [:], [have_libdemangle=no])
fi

if test "$have_libiberty$have_libdemangle" != nono; then
   if htop_search_header_dir demangle.h "$demangle_header_paths"; then
      AC_DEFINE([HAVE_DEMANGLE_H], 1, [Define to 1 if you have the <demangle.h> header file.])
   else
      have_libdemangle=no
      if test "$have_libiberty" != no; then
         AC_CHECK_HEADERS([libiberty/demangle.h], [], [have_libiberty=no])
      fi
   fi
fi

htop_save_CPPFLAGS=$CPPFLAGS
htop_save_LIBS=$LIBS
CPPFLAGS="$AM_CPPFLAGS -I$srcdir $CPPFLAGS"

if test "$demangling_backend_found" = no && test "$have_libiberty" != no; then
   LIBS="-liberty $htop_save_LIBS"

   AC_MSG_CHECKING([whether libiberty cplus_demangle works])
   AC_LINK_IFELSE(
      [AC_LANG_PROGRAM(
         [[
#include <stdlib.h>
#include "generic/ProvideDemangle.h"
/* char* cplus_demangle(const char* mangled, int options); */
         ]], [[
            char* demangled = cplus_demangle("", DMGL_AUTO);
            free(demangled);
         ]]
      )], [
         AC_MSG_RESULT([yes])
         have_libiberty=yes
         demangling_backend_found=yes
         enable_demangling=libiberty
         AC_DEFINE([HAVE_LIBIBERTY_CPLUS_DEMANGLE], [1], [Define to 1 if libiberty supports cplus_demangle function.])
      ], [
         AC_MSG_RESULT([no])
         have_libiberty=no
         LIBS=$htop_save_LIBS
      ]
   )
fi

if test "$demangling_backend_found" = no && test "$have_libdemangle" != no; then
   LIBS="-ldemangle $htop_save_LIBS"

   AC_MSG_CHECKING([whether libdemangle cplus_demangle works])
   AC_LINK_IFELSE(
      [AC_LANG_PROGRAM(
         [[
#include "generic/ProvideDemangle.h"
/* int cplus_demangle(const char* symbol, char* interpretation, size_t size); */
         ]], [[
            static char demangled[1];
            int ret = cplus_demangle("", demangled, sizeof(demangled));
            if (ret == DEMANGLE_ENAME) {
               ret = 0;
            }
            return (ret <= 0 && ret > -126 ? ret : 1);
         ]]
      )], [
         AC_MSG_RESULT([yes])
         have_libdemangle=yes
         demangling_backend_found=yes
         enable_demangling=libdemangle
         AC_DEFINE([HAVE_LIBDEMANGLE_CPLUS_DEMANGLE], [1], [Define to 1 if libdemangle supports cplus_demangle function.])
      ], [
         AC_MSG_RESULT([no])
         have_libdemangle=no
         LIBS=$htop_save_LIBS
      ]
   )
fi

CPPFLAGS=$htop_save_CPPFLAGS

case $enable_demangling in
   no|check)
      enable_demangling=no
      ;;
   yes)
      AC_MSG_ERROR([did not find any backend for --enable-demangling])
      ;;
   *)
      if test "$demangling_backend_found" = no; then
         AC_MSG_ERROR([backend '$enable_demangling' for --enable-demangling is not supported or not found])
      fi
      AC_DEFINE([HAVE_DEMANGLING], [1], [Define to 1 if the demangling is supported.])
      ;;
esac
AM_CONDITIONAL([HAVE_DEMANGLING], [test "$have_demangling" != no])

AC_ARG_ENABLE(
   [hwloc],
   [AS_HELP_STRING(
      [--enable-hwloc],
      [enable hwloc support for CPU affinity; disables affinity support; requires libhwloc @<:@default=no@:>@]
   )],
   [],
   [enable_hwloc=no]
)
case "$enable_hwloc" in
   no)
      ;;
   yes)
      HTOP_PKG_CHECK_MODULES(HWLOC, hwloc,
         [
            AM_CFLAGS="$AM_CFLAGS $HWLOC_CFLAGS"
            LIBS="$LIBS $HWLOC_LIBS"
            AC_DEFINE([HAVE_LIBHWLOC], [1], [Define to 1 if you have the 'hwloc' library (-lhwloc).])
         ], [
            AC_CHECK_LIB([hwloc], [hwloc_get_proc_cpubind], [], [AC_MSG_ERROR([cannot find required library libhwloc])])
            AC_CHECK_HEADERS([hwloc.h], [], [AC_MSG_ERROR([cannot find require header file hwloc.h])])
         ]
      )
      ;;
   *)
      AC_MSG_ERROR([bad value '$enable_hwloc' for --enable-hwloc])
      ;;
esac


AC_ARG_WITH(
   [config],
   [AS_HELP_STRING(
      [--with-config=DIR],
      [configuration path @<:@default=/.config@:>@]
   )],
   [],
   [with_config="/.config"]
)
dnl Performance Co-Pilot configuration location to prevent overwrite
if test "$my_htop_platform" = pcp -a "$with_config" = /.config; then
    with_config="/.pcp"
elif test -z "$with_config"; then
   AC_MSG_ERROR([bad empty value for --with-config option])
fi
AC_DEFINE_UNQUOTED([CONFIGDIR], ["$with_config"], [Configuration path.])

# ----------------------------------------------------------------------


# ----------------------------------------------------------------------
# Checks for Linux features and flags.
# ----------------------------------------------------------------------

AC_ARG_WITH(
   [proc],
   [AS_HELP_STRING(
      [--with-proc=DIR],
      [location of a Linux-compatible proc filesystem @<:@default=/proc@:>@]
   )],
   [],
   [with_proc=/proc]
)
if test -z "$with_proc"; then
   AC_MSG_ERROR([bad empty value for --with-proc option])
fi
AC_DEFINE_UNQUOTED([PROCDIR], ["$with_proc"], [Path of proc filesystem.])


AC_ARG_ENABLE(
   [capabilities],
   [AS_HELP_STRING(
      [--enable-capabilities],
      [enable Linux capabilities support; requires libcap @<:@default=check@:>@]
   )],
   [],
   [enable_capabilities=check]
)
case "$enable_capabilities" in
   no)
      ;;
   check)
      enable_capabilities=yes
      AC_CHECK_LIB([cap], [cap_init], [], [enable_capabilities=no])
      AC_CHECK_HEADERS([sys/capability.h], [], [enable_capabilities=no])
      ;;
   yes)
      AC_CHECK_LIB([cap], [cap_init], [], [AC_MSG_ERROR([cannot find required library libcap])])
      AC_CHECK_HEADERS([sys/capability.h], [], [AC_MSG_ERROR([cannot find required header file sys/capability.h])])
      ;;
   *)
      AC_MSG_ERROR([bad value '$enable_capabilities' for --enable-capabilities])
      ;;
esac


# $1: libnl-3 search path
htop_try_link_libnl3 () {
   htop_save_LDFLAGS=$LDFLAGS
   htop_save_LIBS=$LIBS

   LIBS="-lnl-3 $LIBS"
   if test "x$1" != x; then
      # New library path searched after what user has specified
      LDFLAGS="$LDFLAGS -L$1"
   fi
   AC_LINK_IFELSE(
      [AC_LANG_PROGRAM(
         [[
/* struct nl_sock* nl_socket_alloc(void); */
void* nl_socket_alloc(void);
         ]], [[
         void* sock = nl_socket_alloc();
         ]]
      )],
      [htop_libnl3_link_succeed=yes],
      [htop_libnl3_link_succeed=no]
   )

   LDFLAGS=$htop_save_LDFLAGS
   LIBS=$htop_save_LIBS
} # htop_try_link_libnl3

AC_ARG_ENABLE(
   [delayacct],
   [AS_HELP_STRING(
      [--enable-delayacct],
      [enable Linux delay accounting support; requires libnl-3 and libnl-genl-3 @<:@default=check@:>@]
   )],
   [],
   [enable_delayacct=check]
)
case "$enable_delayacct" in
   no|yes)
      ;;
   check)
      if test "$my_htop_platform" != linux; then
         enable_delayacct=no
      elif test "$enable_static" = yes; then
         enable_delayacct=no
      fi
      ;;
   *)
      AC_MSG_ERROR([bad value '$enable_delayacct' for --enable-delayacct])
      ;;
esac

case "$enable_delayacct" in
   check|yes)
      if test "x${LIBNL3_CFLAGS+y}" = x; then
         HTOP_PKG_CHECK_MODULES(LIBNL3, libnl-3.0, [], [LIBNL3_CFLAGS="-I/usr/include/libnl3"])
      fi

      htop_save_CFLAGS=$CFLAGS
      # New include path searched after what user has specified
      CFLAGS="$CFLAGS $LIBNL3_CFLAGS"
      AC_CHECK_HEADERS(
         [netlink/attr.h netlink/handlers.h netlink/msg.h],
         [],
         [
            if test "$enable_delayacct" = yes; then
               AC_MSG_ERROR([cannot find required header files netlink/attr.h, netlink/handlers.h, netlink/msg.h])
            fi
            enable_delayacct=no
         ]
      )
      CFLAGS=$htop_save_CFLAGS

      if test "$enable_delayacct" != no; then
         AC_MSG_CHECKING([the search path of libnl-3])

         htop_libnl3_link_succeed=no
         htop_try_link_libnl3 "$LIBNL3_LIBDIR"
         if test "$htop_libnl3_link_succeed${LIBNL3_LIBDIR+y}" = no && test "x$PKG_CONFIG" != x; then
            LIBNL3_LIBDIR=`$PKG_CONFIG --variable=libdir libnl-3.0 2>/dev/null`
            if test "x$LIBNL3_LIBDIR" != x; then
               htop_try_link_libnl3 "$LIBNL3_LIBDIR"
            fi
         fi

         if test "x$LIBNL3_LIBDIR" = x; then
            AC_MSG_RESULT([(default)])
         else
            # The path must end with a slash
            LIBNL3_LIBDIR=`echo "x$LIBNL3_LIBDIR" | sed 's/^x//; s|/*$|/|'`
            AC_MSG_RESULT([$LIBNL3_LIBDIR])
         fi
         AC_DEFINE_UNQUOTED([LIBNL3_LIBDIR], ["$LIBNL3_LIBDIR"], [libnl-3 search path; use the default search paths if empty])
         if test "$htop_libnl3_link_succeed" = no; then
            AC_MSG_WARN([libnl-3 binary currently not present; will be needed in htop runtime for delay accounting support])
         fi

         enable_delayacct=yes
      fi
      ;;
esac
if test "$enable_delayacct" = yes; then
   AC_DEFINE([HAVE_DELAYACCT], [1], [Define if delay accounting support should be enabled.])
   AM_CFLAGS="$AM_CFLAGS $LIBNL3_CFLAGS"
fi
AM_CONDITIONAL([HAVE_DELAYACCT], [test "$enable_delayacct" = yes])


AC_ARG_ENABLE(
   [libnl-net],
   [AS_HELP_STRING(
      [--enable-libnl-net],
      [enable socket-level network statistics via NETLINK_SOCK_DIAG; requires libnl-3 @<:@default=check@:>@]
   )],
   [],
   [enable_libnl_net=check]
)
case "$enable_libnl_net" in
   no|yes)
      ;;
   check)
      if test "$my_htop_platform" != linux; then
         enable_libnl_net=no
      elif test "$enable_static" = yes; then
         enable_libnl_net=no
      fi
      ;;
   *)
      AC_MSG_ERROR([bad value '$enable_libnl_net' for --enable-libnl-net])
      ;;
esac

case "$enable_libnl_net" in
   check|yes)
      if test "x${LIBNL3_CFLAGS+y}" = x; then
         HTOP_PKG_CHECK_MODULES(LIBNL3, libnl-3.0, [], [LIBNL3_CFLAGS="-I/usr/include/libnl3"])
      fi

      AC_MSG_CHECKING([the search path of libnl-3])

      htop_libnl3_link_succeed=no
      htop_try_link_libnl3 "$LIBNL3_LIBDIR"
      if test "$htop_libnl3_link_succeed${LIBNL3_LIBDIR+y}" = no && test "x$PKG_CONFIG" != x; then
         LIBNL3_LIBDIR=`$PKG_CONFIG --variable=libdir libnl-3.0 2>/dev/null`
         if test "x$LIBNL3_LIBDIR" != x; then
            htop_try_link_libnl3 "$LIBNL3_LIBDIR"
         fi
      fi

      if test "x$LIBNL3_LIBDIR" = x; then
         AC_MSG_RESULT([(default)])
      else
         # The path must end with a slash
         LIBNL3_LIBDIR=`echo "x$LIBNL3_LIBDIR" | sed 's/^x//; s|/*$|/|'`
         AC_MSG_RESULT([$LIBNL3_LIBDIR])
      fi
      if test "$htop_libnl3_link_succeed" = no; then
         AC_MSG_WARN([libnl-3 binary currently not present; will be needed in htop runtime for socket-level network statistics])
      fi

      enable_libnl_net=yes
      ;;
esac
if test "$enable_libnl_net" = yes; then
   AC_DEFINE([HAVE_LIBNL_NET], [1], [Define if socket-level network statistics should be enabled.])
   if test "$enable_delayacct" != yes; then
      AC_DEFINE_UNQUOTED([LIBNL3_LIBDIR], ["$LIBNL3_LIBDIR"], [libnl-3 search path; use the default search paths if empty])
   fi
fi
AM_CONDITIONAL([HAVE_LIBNL_NET], [test "$enable_libnl_net" = yes])


AC_ARG_ENABLE(
   [sensors],
   [AS_HELP_STRING(
      [--enable-sensors],
      [enable libsensors support for reading temperature data; requires only libsensors headers at compile time, at runtime libsensors is loaded via dlopen @<:@default=check@:>@]
   )],
   [],
   [enable_sensors=check]
)
case "$enable_sensors" in
   no)
      ;;
   check)
      enable_sensors=yes
      if test "$enable_static" = yes; then
         AC_CHECK_LIB([sensors], [sensors_init], [], [enable_sensors=no])
      fi
      AC_CHECK_HEADERS([sensors/sensors.h], [], [enable_sensors=no])
      ;;
   yes)
      if test "$enable_static" = yes; then
         AC_CHECK_LIB([sensors], [sensors_init], [], [AC_MSG_ERROR([cannot find required library libsensors])])
      fi
      AC_CHECK_HEADERS([sensors/sensors.h], [], [AC_MSG_ERROR([cannot find required header file sensors/sensors.h])])
      ;;
   *)
      AC_MSG_ERROR([bad value '$enable_sensors' for --enable-sensors])
      ;;
esac
if test "$enable_sensors" = yes || test "$my_htop_platform" = freebsd; then
   AC_DEFINE([BUILD_WITH_CPU_TEMP], [1], [Define if CPU temperature option should be enabled.])
fi


AC_ARG_ENABLE(
   [ebpf],
   [AS_HELP_STRING(
      [--enable-ebpf],
      [check the build prerequisites of the eBPF based features (libbpf headers and clang or the bpf-unknown-none-gcc/bpf-gcc cross-compiler); adds no runtime behaviour by itself, see --enable-ebpf-netio and --enable-ebpf-procmon @<:@default=check@:>@]
   )],
   [],
   [enable_ebpf=check]
)
AC_ARG_ENABLE(
   [ebpf-netio],
   [AS_HELP_STRING(
      [--enable-ebpf-netio],
      [enable eBPF based per-process network bandwidth columns; implies --enable-ebpf, at runtime libbpf is loaded via dlopen @<:@default=check@:>@]
   )],
   [],
   [enable_ebpf_netio=check]
)
case "$enable_ebpf_netio" in
   no|check)
      ;;
   yes)
      if test "$enable_ebpf" = no; then
         AC_MSG_ERROR([--enable-ebpf-netio requires eBPF support, which --disable-ebpf turns off])
      fi
      enable_ebpf=yes
      ;;
   *)
      AC_MSG_ERROR([bad value '$enable_ebpf_netio' for --enable-ebpf-netio])
      ;;
esac
AC_ARG_ENABLE(
   [ebpf-procmon],
   [AS_HELP_STRING(
      [--enable-ebpf-procmon],
      [enable eBPF based tracking of process and thread start and exit; implies --enable-ebpf, at runtime libbpf is loaded via dlopen and kernel BTF is required @<:@default=check@:>@]
   )],
   [],
   [enable_ebpf_procmon=check]
)
case "$enable_ebpf_procmon" in
   no|check)
      ;;
   yes)
      if test "$enable_ebpf" = no; then
         AC_MSG_ERROR([--enable-ebpf-procmon requires eBPF support, which --disable-ebpf turns off])
      fi
      enable_ebpf=yes
      ;;
   *)
      AC_MSG_ERROR([bad value '$enable_ebpf_procmon' for --enable-ebpf-procmon])
      ;;
esac
AC_PATH_PROG([CLANG], [clang], [], [$PATH])
AC_PATH_PROGS([BPF_CC], [bpf-unknown-none-gcc bpf-gcc], [], [$PATH])
case "$enable_ebpf" in
   no)
      ;;
   check)
      if test "$my_htop_platform" != linux; then
         enable_ebpf=no
      elif test "$enable_static" = yes; then
         enable_ebpf=no
      elif test -z "$CLANG" && test -z "$BPF_CC"; then
         enable_ebpf=no
      else
         enable_ebpf=yes
         AC_CHECK_HEADERS([bpf/libbpf.h], [], [enable_ebpf=no])
      fi
      ;;
   yes)
      if test -z "$CLANG" && test -z "$BPF_CC"; then
         AC_MSG_ERROR([cannot find required tool clang, bpf-unknown-none-gcc or bpf-gcc for --enable-ebpf])
      fi
      AC_CHECK_HEADERS([bpf/libbpf.h], [], [AC_MSG_ERROR([cannot find required header file bpf/libbpf.h])])
      ;;
   *)
      AC_MSG_ERROR([bad value '$enable_ebpf' for --enable-ebpf])
      ;;
esac
if test "$enable_ebpf" = yes; then
   AC_DEFINE([HAVE_EBPF], [1], [Define if the build prerequisites of the eBPF based features are available.])

   # Select the compiler for the eBPF program: clang with -target bpf, or the
   # GCC BPF cross-compiler (bpf-unknown-none-gcc, or bpf-gcc as shipped by
   # Debian's gcc-bpf).
   if test -n "$CLANG"; then
      HTop_BPF_CC="$CLANG"
      htop_bpf_cc_flags="-target bpf"
   else
      HTop_BPF_CC="$BPF_CC"
      htop_bpf_cc_flags="-std=gnu11"
   fi

   AC_PATH_TOOL([HTop_LD], [ld], [])
   if test -z "$HTop_LD"; then
      AC_MSG_ERROR([cannot find required tool ld for --enable-ebpf])
   fi
   AC_CHECK_TOOL([OBJCOPY], [objcopy], [])
   if test -z "$OBJCOPY"; then
      AC_MSG_ERROR([cannot find required tool objcopy for --enable-ebpf])
   fi

   # A BPF compiler does not add the multiarch include directory that
   # provides the asm/ UAPI headers needed by linux/bpf.h and friends, so
   # fall back to the build host's C compiler to find the directory.
   GCC_MULTIARCH="$($CC -print-multiarch 2>/dev/null)"
   if test -z "$GCC_MULTIARCH" && command -v cc >/dev/null 2>&1; then
      GCC_MULTIARCH="$(cc -print-multiarch 2>/dev/null)"
   fi
   if test -z "$GCC_MULTIARCH" && command -v gcc >/dev/null 2>&1; then
      GCC_MULTIARCH="$(gcc -print-multiarch 2>/dev/null)"
   fi
   if test -n "$GCC_MULTIARCH" && test -d "/usr/include/$GCC_MULTIARCH"; then
      HTOP_BPF_INCLUDES="-I/usr/include/$GCC_MULTIARCH"
   else
      HTOP_BPF_INCLUDES=""
   fi
   if test -z "$CLANG"; then
      # The GCC BPF cross-compiler does not search the host's /usr/include
      # either, where linux/bpf.h and the libbpf headers are installed.
      # Search it last so the compiler's own freestanding headers win.
      HTOP_BPF_INCLUDES="-idirafter /usr/include $HTOP_BPF_INCLUDES"
   fi
   AC_SUBST([HTOP_BPF_INCLUDES])

   # The eBPF program is compiled for the local architecture it will run on.
   case "$host_cpu" in
      x86_64|amd64) htop_bpf_arch=x86 ;;
      aarch64|arm64) htop_bpf_arch=arm64 ;;
      arm*|armv*) htop_bpf_arch=arm ;;
      s390x) htop_bpf_arch=s390x ;;
      riscv64) htop_bpf_arch=riscv ;;
      powerpc64le|ppc64le) htop_bpf_arch=powerpc ;;
      *) htop_bpf_arch=unknown ;;
   esac
   if test "$htop_bpf_arch" = unknown; then
      AC_MSG_ERROR([cannot determine eBPF architecture for host '$host_cpu' required by --enable-ebpf])
   fi
fi
AC_SUBST([CLANG])
AC_SUBST([BPF_CC])
AC_SUBST([HTop_BPF_CC])
AC_SUBST([htop_bpf_cc_flags])
AC_SUBST([HTop_LD])
AC_SUBST([htop_bpf_arch])
AM_CONDITIONAL([HAVE_EBPF], [test "$enable_ebpf" = yes])

if test "$enable_ebpf_netio" = check; then
   enable_ebpf_netio="$enable_ebpf"
fi
if test "$enable_ebpf_netio" = yes; then
   AC_DEFINE([HAVE_EBPF_NETIO], [1], [Define if eBPF based per-process network bandwidth columns should be enabled.])
fi
AM_CONDITIONAL([HAVE_EBPF_NETIO], [test "$enable_ebpf_netio" = yes])

if test "$enable_ebpf_procmon" = check; then
   enable_ebpf_procmon="$enable_ebpf"
fi
if test "$enable_ebpf_procmon" = yes; then
   AC_DEFINE([HAVE_EBPF_PROCMON], [1], [Define if eBPF based tracking of process start and exit should be enabled.])
fi
AM_CONDITIONAL([HAVE_EBPF_PROCMON], [test "$enable_ebpf_procmon" = yes])

# ----------------------------------------------------------------------


# ----------------------------------------------------------------------
# Checks for compiler warnings.
# ----------------------------------------------------------------------

AM_CFLAGS="$AM_CFLAGS\
 -Wall\
 -Wcast-align\
 -Wcast-qual\
 -Wextra\
 -Wfloat-equal\
 -Wformat=2\
 -Winit-self\
 -Wmissing-format-attribute\
 -Wmissing-noreturn\
 -Wmissing-prototypes\
 -Wpointer-arith\
 -Wshadow\
 -Wstrict-prototypes\
 -Wundef\
 -Wunused\
 -Wwrite-strings"

m4_ifdef(
   [AX_CHECK_COMPILE_FLAG],
   [
      dnl During the check of '-Wextra-semi-stmt' we must treat
      dnl 'extra-semi-stmt' as a non-error because the AC_LANG_PROGRAM
      dnl template will generate a warning of this (by design).
      AX_CHECK_COMPILE_FLAG(
         [-Wextra-semi-stmt],
         [AM_CFLAGS="$AM_CFLAGS -Wextra-semi-stmt"],
         [],
         [-Wno-error=extra-semi-stmt]
      )

      AX_CHECK_COMPILE_FLAG(
         [-Wimplicit-int-conversion],
         [AM_CFLAGS="$AM_CFLAGS -Wimplicit-int-conversion"]
      )
      AX_CHECK_COMPILE_FLAG(
         [-Wnull-dereference],
         [AM_CFLAGS="$AM_CFLAGS -Wnull-dereference"]
      )

      dnl Some C libraries use C11 _Generic in their headers even with
      dnl -std=c99. Check for the positive warning so only compilers that
      dnl know it are given the suppression flag.
      AX_CHECK_COMPILE_FLAG(
         [-Wc11-extensions],
         [AM_CFLAGS="$AM_CFLAGS -Wno-c11-extensions"]
      )
   ], [
      m4_warn(
         [syntax],
         [module m4/ax_check_compile_flag.m4 is missing]
      )
   ]
)

AC_ARG_ENABLE(
   [werror],
   [AS_HELP_STRING(
      [--enable-werror],
      [Treat warnings as errors @<:@default=no@:>@]
   )],
   [],
   [enable_werror=no]
)
if test "x$enable_werror" = xyes; then
   AM_CFLAGS="$AM_CFLAGS -Werror"
fi

AC_ARG_ENABLE(
   [debug],
   [AS_HELP_STRING(
      [--enable-debug],
      [Enable compiling with maximum debug info, asserts and internal sanity checks @<:@default=no@:>@]
   )],
   [],
   [enable_debug=no]
)
if test "x$enable_debug" != xyes; then
   AM_CPPFLAGS="$AM_CPPFLAGS -DNDEBUG"

   AC_COMPILE_IFELSE(
      [AC_LANG_SOURCE([[
#ifdef __SUPPORT_SNAN__
#error "signaling NaN support not recommended"
#endif
      ]])],
      [:],
      [
         warning_msg="signaling NaN support is enabled; not recommended for htop"
         case "$CC" in
         *gcc*)
            warning_msg="$warning_msg (use '-fno-signaling-nans' compiler flag to disable)"
            ;;
         esac
         AC_MSG_WARN([$warning_msg])
      ]
   )
else
   AM_CPPFLAGS="$AM_CPPFLAGS -ggdb3"
fi


AC_SUBST([AM_CFLAGS])
AC_SUBST([AM_CPPFLAGS])

# ----------------------------------------------------------------------


# ----------------------------------------------------------------------
# We're done, let's go!
# ----------------------------------------------------------------------

AC_DEFINE_UNQUOTED([COPYRIGHT], ["(C) 2004-2019 Hisham Muhammad. (C) 2020-2026 htop dev team."], [Copyright message.])

AM_CONDITIONAL([HTOP_LINUX], [test "$my_htop_platform" = linux])
AM_CONDITIONAL([HTOP_FREEBSD], [test "$my_htop_platform" = freebsd])
AM_CONDITIONAL([HTOP_DRAGONFLYBSD], [test "$my_htop_platform" = dragonflybsd])
AM_CONDITIONAL([HTOP_NETBSD], [test "$my_htop_platform" = netbsd])
AM_CONDITIONAL([HTOP_OPENBSD], [test "$my_htop_platform" = openbsd])
AM_CONDITIONAL([HTOP_DARWIN], [test "$my_htop_platform" = darwin])
AM_CONDITIONAL([HTOP_SOLARIS], [test "$my_htop_platform" = solaris])
AM_CONDITIONAL([HTOP_PCP], [test "$my_htop_platform" = pcp])
AM_CONDITIONAL([HTOP_UNSUPPORTED], [test "$my_htop_platform" = unsupported])

AC_SUBST(my_htop_platform)
AC_CONFIG_FILES([Makefile htop.1])
AC_OUTPUT

if test "$my_htop_platform" = unsupported; then
   echo ""
   echo "****************************************************************"
   echo "WARNING! This platform is not currently supported by htop."
   echo ""
   echo "The code will build, but it will produce a dummy version of htop"
   echo "which shows no processes, using the files from the unsupported/"
   echo "directory. This is meant to be a skeleton, to be used as a"
   echo "starting point if you are porting htop to a new platform."
   echo "****************************************************************"
   echo ""
fi

htop_net_columns=""
if test "$enable_ebpf_netio" = yes; then
   htop_net_columns="eBPF, "
fi
if test "$enable_libnl_net" = yes; then
   htop_net_columns="${htop_net_columns}netlink, "
fi
htop_net_columns="${htop_net_columns}read/write"

AC_MSG_RESULT([
  ${PACKAGE_NAME} ${VERSION}

  platform:                      $my_htop_platform ($host_os)
  (Linux) proc directory:        $with_proc
  (Linux) delay accounting:      $enable_delayacct
  (Linux) sensors:               $enable_sensors
  (Linux) eBPF monitoring:       $enable_ebpf
  (Linux) net columns:           $htop_net_columns
  (Linux) process monitoring:    $enable_ebpf_procmon
  (Linux) capabilities:          $enable_capabilities
  unicode:                       $enable_unicode
  affinity:                      $enable_affinity
  backtrace:                     $enable_backtrace
  demangling:                    $enable_demangling
  hwloc:                         $enable_hwloc
  debug:                         $enable_debug
  static:                        $enable_static
])
