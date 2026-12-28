PHP_ARG_ENABLE([fhreads],
  [whether to enable fhreads],
  [AS_HELP_STRING([--enable-fhreads], [Enable fast threads])])

PHP_ARG_ENABLE([fhreads-tsan],
  [whether to build fhreads for ThreadSanitizer],
  [AS_HELP_STRING([--enable-fhreads-tsan], [Use locks that ThreadSanitizer understands])], [no], [no])

if test "$PHP_FHREADS" != "no"; then
  AC_MSG_CHECKING([for ZTS])
  if test "$PHP_THREAD_SAFETY" = "no"; then
    AC_MSG_ERROR([fhreads requires a thread safe build of PHP, please configure PHP with --enable-zts])
  fi
  AC_MSG_RESULT([yes])

  if test "$PHP_FHREADS_TSAN" = "yes"; then
    FH_CFLAGS="-DFH_TSAN=1"
  fi

  PHP_NEW_EXTENSION([fhreads],
    [fhreads.c src/sync.c src/value.c src/copy.c src/object.c src/queue.c src/gc.c src/thread.c],
    [$ext_shared],,
    [-std=gnu11 -Wall -Wextra -Wno-unused-parameter -Wno-sign-compare -DZEND_ENABLE_STATIC_TSRMLS_CACHE=1 $FH_CFLAGS])
  PHP_ADD_BUILD_DIR([$ext_builddir/src], [1])
  PHP_SUBST([FHREADS_SHARED_LIBADD])
fi
