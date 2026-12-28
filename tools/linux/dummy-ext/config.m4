dnl tsprobe: starts PHP requests in plain pthreads, nothing else. Used to test
dnl these scripts and to find out what ThreadSanitizer reports about PHP itself.
PHP_ARG_ENABLE([tsprobe], [whether to enable tsprobe], [AS_HELP_STRING([--enable-tsprobe], [Enable tsprobe])])
if test "$PHP_TSPROBE" != "no"; then
  PHP_NEW_EXTENSION(tsprobe, tsprobe.c, $ext_shared,, -DZEND_ENABLE_STATIC_TSRMLS_CACHE=1)
fi
