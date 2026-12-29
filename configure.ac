AC_PREREQ([2.71])
AC_INIT([acrossdown], [1.0.0])
AC_CONFIG_SRCDIR([src/main.c])
AC_CONFIG_HEADERS([config.h])
AC_CONFIG_AUX_DIR([build-aux])
AC_CONFIG_MACRO_DIRS([m4])
AM_INIT_AUTOMAKE([foreign subdir-objects -Wall])
AM_SILENT_RULES([yes])

AC_PROG_CC
AC_USE_SYSTEM_EXTENSIONS

# The code is written in C23. -std=c2x is what older compilers call it.
AC_CACHE_CHECK([for the $CC option to enable C23], [ad_cv_prog_cc_c23], [
  ad_cv_prog_cc_c23=unsupported
  ad_save_CFLAGS=$CFLAGS
  for ad_opt in -std=c23 -std=c2x; do
    CFLAGS="$ad_save_CFLAGS $ad_opt"
    AC_COMPILE_IFELSE([AC_LANG_SOURCE([[
      #if __STDC_VERSION__ < 202000L
      # error "not C23"
      #endif
      enum small : unsigned char { SMALL_ONE = 1 };
      constexpr int size = 4;
      static_assert(sizeof(enum small) == 1);
      [[nodiscard]] static bool ok(const int *p) { return p != nullptr; }
      int main(void) { int a[size] = {}; return ok(a) ? 0 : 1; }
    ]])], [ad_cv_prog_cc_c23=$ad_opt; break])
  done
  CFLAGS=$ad_save_CFLAGS
])
AS_IF([test "x$ad_cv_prog_cc_c23" = xunsupported],
  [AC_MSG_ERROR([a C23 compiler is required (GCC 13+ or Clang 19+)])])
AC_SUBST([C23_CFLAGS], [$ad_cv_prog_cc_c23])

PKG_PROG_PKG_CONFIG
PKG_CHECK_MODULES([NCURSES], [ncursesw], [], [AC_MSG_ERROR([
ncursesw development files not found. On Debian/Ubuntu:
    sudo apt install libncurses-dev])])
PKG_CHECK_MODULES([CURL], [libcurl >= 7.62], [], [AC_MSG_ERROR([
libcurl development files not found. On Debian/Ubuntu:
    sudo apt install libcurl4-openssl-dev])])

AC_CONFIG_FILES([Makefile])
AC_OUTPUT
