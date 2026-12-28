/* The least an extension has to do to run PHP code in a second thread. Whatever
 * a sanitizer reports here comes from the engine. */
#ifdef HAVE_CONFIG_H
# include "config.h"
#endif
#include "php.h"
#include "php_main.h"
#include "SAPI.h"
#include "zend_exceptions.h"
#include "zend_strtod.h"
#include <pthread.h>

ZEND_TSRMLS_CACHE_DEFINE()

typedef struct {
	pthread_t thread;
	const char *code; /* owned by the caller, which waits for the thread */
	size_t len;
	zend_long repeat;
	void *server_context;
	bool ok;
} probe;

static void *probe_main(void *arg)
{
	probe *p = arg;

	ts_resource(0);
	ZEND_TSRMLS_CACHE_UPDATE();
	zend_update_current_locale();
	p->ok = true;
	for (zend_long i = 0; i < p->repeat && p->ok; i++) {
		SG(server_context) = p->server_context;
		PG(expose_php) = 0;
		PG(auto_globals_jit) = 1;
		if (php_request_startup() != SUCCESS) {
			p->ok = false;
			break;
		}
		PG(during_request_startup) = 0;
		SG(sapi_started) = 0;
		SG(headers_sent) = 1;
		SG(request_info).no_headers = 1;
		zend_first_try {
			p->ok = zend_eval_stringl(p->code, p->len, NULL, "tsprobe") == SUCCESS && !EG(exception);
			if (EG(exception)) {
				zend_exception_error(EG(exception), E_WARNING);
			}
		} zend_catch {
			p->ok = false;
		} zend_end_try();
		php_request_shutdown(NULL);
	}
	/* Per-thread free lists; the engine itself only releases the main thread's. */
	zend_shutdown_strtod();
	ts_free_thread();
	return NULL;
}

ZEND_BEGIN_ARG_WITH_RETURN_TYPE_INFO_EX(arginfo_tsprobe_run, 0, 2, IS_LONG, 0)
	ZEND_ARG_TYPE_INFO(0, code, IS_STRING, 0)
	ZEND_ARG_TYPE_INFO(0, threads, IS_LONG, 0)
	ZEND_ARG_TYPE_INFO_WITH_DEFAULT_VALUE(0, repeat, IS_LONG, 0, "1")
ZEND_END_ARG_INFO()

/* Evaluates code in the given number of threads at the same time, repeat times
 * each, and returns how many threads succeeded. */
PHP_FUNCTION(tsprobe_run)
{
	zend_string *code;
	zend_long threads, repeat = 1, ok = 0;

	ZEND_PARSE_PARAMETERS_START(2, 3)
		Z_PARAM_STR(code)
		Z_PARAM_LONG(threads)
		Z_PARAM_OPTIONAL
		Z_PARAM_LONG(repeat)
	ZEND_PARSE_PARAMETERS_END();
	if (threads < 1 || threads > 256) {
		zend_argument_value_error(2, "must be between 1 and 256");
		RETURN_THROWS();
	}

	probe *probes = safe_emalloc(threads, sizeof(probe), 0);
	zend_long started = 0;
	for (; started < threads; started++) {
		probe *p = &probes[started];
		*p = (probe) {.code = ZSTR_VAL(code), .len = ZSTR_LEN(code), .repeat = repeat,
			.server_context = SG(server_context)};
		if (pthread_create(&p->thread, NULL, probe_main, p) != 0) {
			break;
		}
	}
	for (zend_long i = 0; i < started; i++) {
		pthread_join(probes[i].thread, NULL);
		ok += probes[i].ok;
	}
	efree(probes);
	RETURN_LONG(ok);
}

static const zend_function_entry tsprobe_functions[] = {
	PHP_FE(tsprobe_run, arginfo_tsprobe_run)
	PHP_FE_END
};

ZEND_BEGIN_MODULE_GLOBALS(tsprobe)
	int unused;
ZEND_END_MODULE_GLOBALS(tsprobe)
ZEND_DECLARE_MODULE_GLOBALS(tsprobe)

static PHP_GINIT_FUNCTION(tsprobe)
{
#ifdef COMPILE_DL_TSPROBE
	ZEND_TSRMLS_CACHE_UPDATE();
#endif
}

zend_module_entry tsprobe_module_entry = {
	STANDARD_MODULE_HEADER, "tsprobe", tsprobe_functions, NULL, NULL, NULL, NULL, NULL, "1.0",
	PHP_MODULE_GLOBALS(tsprobe), PHP_GINIT(tsprobe), NULL, NULL, STANDARD_MODULE_PROPERTIES_EX
};
#ifdef COMPILE_DL_TSPROBE
ZEND_GET_MODULE(tsprobe)
#endif
