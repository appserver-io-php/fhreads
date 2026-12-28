/*
 * fhreads - fast threads for PHP
 *
 * Module definition and the PHP classes. API of pthreads v2 by Joe Watkins,
 * with those additions of v3 that do not conflict.
 */
#include "php_fhreads.h"
#include "ext/standard/info.h"
#include "php_ini.h"

#include <errno.h>

ZEND_DECLARE_MODULE_GLOBALS(fhreads)

#ifdef COMPILE_DL_FHREADS
ZEND_TSRMLS_CACHE_DEFINE()
#endif

zend_class_entry *fh_ce_threaded, *fh_ce_volatile, *fh_ce_thread, *fh_ce_worker;
zend_class_entry *fh_ce_collectable, *fh_ce_pool, *fh_ce_mutex, *fh_ce_cond;
zend_class_entry *fh_ce_queue, *fh_ce_atomic;

#define FH_THROW(code, ...) zend_throw_exception_ex(spl_ce_RuntimeException, code, __VA_ARGS__)
#define FH_THIS_NAME() ZSTR_VAL(Z_OBJCE_P(ZEND_THIS)->name)
#define FH_THIS_ID() fh_thread_id(FH_THIS()->shared->thread)

/* {{{ Threaded */
PHP_METHOD(Threaded, run) {
	ZEND_PARSE_PARAMETERS_NONE();
	fh_call_from(FH_THIS()->shared, Z_OBJ_P(ZEND_THIS), return_value);
}

PHP_METHOD(Threaded, wait) {
	fh_shared *s = FH_THIS()->shared;
	zend_long timeout = 0;

	ZEND_PARSE_PARAMETERS_START(0, 1)
		Z_PARAM_OPTIONAL
		Z_PARAM_LONG(timeout)
	ZEND_PARSE_PARAMETERS_END();

	if (s->thread && fh_thread_is_over(s->thread)) {
		RETURN_FALSE; /* nobody is left who could notify */
	}
	RETURN_BOOL(fh_monitor_wait(fh_shared_monitor(s), timeout));
}

PHP_METHOD(Threaded, notify) {
	ZEND_PARSE_PARAMETERS_NONE();
	fh_monitor_notify(fh_shared_monitor(FH_THIS()->shared), true);
	RETURN_TRUE;
}

PHP_METHOD(Threaded, notifyOne) {
	ZEND_PARSE_PARAMETERS_NONE();
	fh_monitor_notify(fh_shared_monitor(FH_THIS()->shared), false);
	RETURN_TRUE;
}

static bool fh_state(fh_shared *s, uint32_t bit) {
	return (atomic_load_explicit(&s->state, memory_order_acquire) & bit) != 0;
}

PHP_METHOD(Threaded, isRunning) {
	ZEND_PARSE_PARAMETERS_NONE();
	RETURN_BOOL(fh_state(FH_THIS()->shared, FH_ST_RUNNING));
}

PHP_METHOD(Threaded, isWaiting) {
	ZEND_PARSE_PARAMETERS_NONE();
	fh_monitor *m = atomic_load_explicit(&FH_THIS()->shared->monitor, memory_order_acquire);
	RETURN_BOOL(m && fh_monitor_has_waiters(m));
}

PHP_METHOD(Threaded, isTerminated) {
	ZEND_PARSE_PARAMETERS_NONE();
	RETURN_BOOL(fh_state(FH_THIS()->shared, FH_ST_ERROR));
}

PHP_METHOD(Threaded, getTerminationInfo) {
	ZEND_PARSE_PARAMETERS_NONE();
	fh_error *error = fh_error_get(FH_THIS()->shared);
	if (!error) {
		RETURN_FALSE;
	}
	array_init(return_value);
	if (error->scope) {
		add_assoc_string(return_value, "scope", error->scope);
	}
	if (error->function) {
		add_assoc_string(return_value, "function", error->function);
	}
	if (error->file) {
		add_assoc_string(return_value, "file", error->file);
		add_assoc_long(return_value, "line", error->line);
	}
	if (error->message) {
		add_assoc_string(return_value, "message", error->message);
	}
	fh_error_free(error);
}

PHP_METHOD(Threaded, synchronized) {
	zend_fcall_info fci;
	zend_fcall_info_cache fcc;
	zval result;

	zval *closure = ZEND_CALL_ARG(execute_data, 1);
	if (EXPECTED(ZEND_NUM_ARGS() && Z_TYPE_P(closure) == IS_OBJECT && Z_OBJCE_P(closure) == zend_ce_closure
	 && !(ZEND_CALL_INFO(execute_data) & ZEND_CALL_HAS_EXTRA_NAMED_PARAMS))) {
		/* The usual case: what the macros below would find out, only faster. */
		Z_OBJ_HANDLER_P(closure, get_closure)(Z_OBJ_P(closure), &fcc.calling_scope, &fcc.function_handler, &fcc.object, true);
		fcc.called_scope = fcc.calling_scope;
		fcc.closure = Z_OBJ_P(closure);
		fci = (zend_fcall_info) { .size = sizeof(fci), .param_count = ZEND_NUM_ARGS() - 1, .params = closure + 1, .object = fcc.object };
		ZVAL_COPY_VALUE(&fci.function_name, closure);
	} else {
		ZEND_PARSE_PARAMETERS_START(1, -1)
			Z_PARAM_FUNC(fci, fcc)
			Z_PARAM_VARIADIC_WITH_NAMED(fci.params, fci.param_count, fci.named_params)
		ZEND_PARSE_PARAMETERS_END();
	}

	fh_monitor *m = fh_shared_monitor(FH_THIS()->shared);
	ZVAL_UNDEF(&result);
	fci.retval = &result;
	fh_monitor_enter(m);
	zend_try {
		zend_call_function(&fci, &fcc);
	} zend_catch {
		fh_monitor_abandon(m);
		zend_bailout();
	} zend_end_try();
	fh_monitor_leave(m);

	if (!Z_ISUNDEF(result)) {
		if (Z_ISREF(result)) {
			zend_unwrap_reference(&result);
		}
		RETVAL_COPY_VALUE(&result);
	}
}

/* Queue and Atomic do not allow what would change or lock their store. */
#define FH_NOT_SEALED() do { \
	if (UNEXPECTED(Z_OBJ_P(ZEND_THIS)->handlers == &fh_sealed_handlers)) { \
		fh_sealed_error(Z_OBJCE_P(ZEND_THIS)); \
		RETURN_THROWS(); \
	} \
} while (0)

PHP_METHOD(Threaded, lock) {
	ZEND_PARSE_PARAMETERS_NONE();
	FH_NOT_SEALED();
	RETURN_BOOL(fh_store_explicit_lock(FH_THIS()->shared));
}

PHP_METHOD(Threaded, unlock) {
	ZEND_PARSE_PARAMETERS_NONE();
	RETURN_BOOL(fh_store_explicit_unlock(FH_THIS()->shared));
}

PHP_METHOD(Threaded, merge) {
	zval *from;
	bool overwrite = true;

	ZEND_PARSE_PARAMETERS_START(1, 2)
		Z_PARAM_ZVAL(from)
		Z_PARAM_OPTIONAL
		Z_PARAM_BOOL(overwrite)
	ZEND_PARSE_PARAMETERS_END();
	FH_NOT_SEALED();
	RETURN_BOOL(fh_store_merge(FH_THIS(), from, overwrite));
}

PHP_METHOD(Threaded, shift) {
	ZEND_PARSE_PARAMETERS_NONE();
	FH_NOT_SEALED();
	fh_store_take(FH_THIS(), false, return_value, NULL);
}

PHP_METHOD(Threaded, pop) {
	ZEND_PARSE_PARAMETERS_NONE();
	FH_NOT_SEALED();
	fh_store_take(FH_THIS(), true, return_value, NULL);
}

PHP_METHOD(Threaded, chunk) {
	zend_long size;
	bool preserve = false;

	ZEND_PARSE_PARAMETERS_START(1, 2)
		Z_PARAM_LONG(size)
		Z_PARAM_OPTIONAL
		Z_PARAM_BOOL(preserve)
	ZEND_PARSE_PARAMETERS_END();
	FH_NOT_SEALED();
	fh_store_chunk(FH_THIS(), size, preserve, return_value);
}

PHP_METHOD(Threaded, count) {
	ZEND_PARSE_PARAMETERS_NONE();
	RETURN_LONG(fh_store_count(FH_THIS()->shared));
}

PHP_METHOD(Threaded, isGarbage) {
	ZEND_PARSE_PARAMETERS_NONE();
	RETURN_BOOL(fh_state(FH_THIS()->shared, FH_ST_DONE));
}

PHP_METHOD(Threaded, extend) {
	zend_class_entry *ce = NULL;
	ZEND_PARSE_PARAMETERS_START(1, 1)
		Z_PARAM_CLASS(ce)
	ZEND_PARSE_PARAMETERS_END();

	if (instanceof_function(ce, zend_get_called_scope(execute_data))) {
		RETURN_TRUE;
	}
	/* Classes are immutable and shared since PHP 7.4. */
	FH_THROW(0, "fhreads cannot change the parent of %s at runtime, declare it with \"extends %s\"",
		ZSTR_VAL(ce->name), ZSTR_VAL(zend_get_called_scope(execute_data)->name));
}

PHP_METHOD(Threaded, from) {
	zend_class_entry *scope = zend_get_called_scope(execute_data);
	zval *run, *ctor = NULL;
	HashTable *args = NULL;

	ZEND_PARSE_PARAMETERS_START(1, 3)
		Z_PARAM_OBJECT_OF_CLASS(run, zend_ce_closure)
		Z_PARAM_OPTIONAL
		Z_PARAM_OBJECT_OF_CLASS_OR_NULL(ctor, zend_ce_closure)
		Z_PARAM_ARRAY_HT(args)
	ZEND_PARSE_PARAMETERS_END();

	if (zend_get_closure_method_def(Z_OBJ_P(run))->common.required_num_args > 0) {
		FH_THROW(0, "fhreads has detected that %s::run must not have arguments", ZSTR_VAL(scope->name));
		RETURN_THROWS();
	}
	if (object_init_ex(return_value, scope) != SUCCESS) {
		RETURN_THROWS();
	}

	fh_shared *s = fh_from_obj(Z_OBJ_P(return_value))->shared;
	/* Nobody else knows the object yet, so no lock is needed. */
	if (!fh_value_save(&s->run, run, false)) {
		ZVAL_UNDEF(&s->run);
		zval_ptr_dtor(return_value);
		ZVAL_NULL(return_value);
		RETURN_THROWS();
	}
	atomic_store_explicit(&s->compound, true, memory_order_relaxed);
	if (ctor) {
		zval result;
		ZVAL_UNDEF(&result);
		fh_call_bound(ctor, Z_OBJ_P(return_value), &result, args);
		zval_ptr_dtor(&result);
	}
}

PHP_METHOD(Threaded, offsetGet) {
	zval *offset;
	ZEND_PARSE_PARAMETERS_START(1, 1)
		Z_PARAM_ZVAL(offset)
	ZEND_PARSE_PARAMETERS_END();
	fh_offset_get(Z_OBJ_P(ZEND_THIS), offset, return_value);
}

PHP_METHOD(Threaded, offsetSet) {
	zval *offset, *value;
	ZEND_PARSE_PARAMETERS_START(2, 2)
		Z_PARAM_ZVAL(offset)
		Z_PARAM_ZVAL(value)
	ZEND_PARSE_PARAMETERS_END();
	FH_NOT_SEALED();
	fh_offset_set(Z_OBJ_P(ZEND_THIS), offset, value);
}

PHP_METHOD(Threaded, offsetExists) {
	zval *offset;
	ZEND_PARSE_PARAMETERS_START(1, 1)
		Z_PARAM_ZVAL(offset)
	ZEND_PARSE_PARAMETERS_END();
	RETURN_BOOL(fh_offset_exists(Z_OBJ_P(ZEND_THIS), offset));
}

PHP_METHOD(Threaded, offsetUnset) {
	zval *offset;
	ZEND_PARSE_PARAMETERS_START(1, 1)
		Z_PARAM_ZVAL(offset)
	ZEND_PARSE_PARAMETERS_END();
	FH_NOT_SEALED();
	fh_offset_unset(Z_OBJ_P(ZEND_THIS), offset);
}

PHP_METHOD(Threaded, getIterator) {
	ZEND_PARSE_PARAMETERS_NONE();
	zend_create_internal_iterator_zval(return_value, ZEND_THIS);
}
/* }}} */

/* {{{ Collectable */
PHP_METHOD(Collectable, isGarbage) {
	zval rv, *garbage;
	ZEND_PARSE_PARAMETERS_NONE();
	ZVAL_UNDEF(&rv);
	garbage = zend_read_property(fh_ce_collectable, Z_OBJ_P(ZEND_THIS), ZEND_STRL("garbage"), 1, &rv);
	RETVAL_BOOL(zend_is_true(garbage));
	if (garbage == &rv) {
		zval_ptr_dtor(&rv);
	}
}

PHP_METHOD(Collectable, setGarbage) {
	ZEND_PARSE_PARAMETERS_NONE();
	zend_update_property_bool(fh_ce_collectable, Z_OBJ_P(ZEND_THIS), ZEND_STRL("garbage"), 1);
}
/* }}} */

/* {{{ Thread */
PHP_METHOD(Thread, start) {
	zend_long options = FH_INHERIT_ALL;

	ZEND_PARSE_PARAMETERS_START(0, 1)
		Z_PARAM_OPTIONAL
		Z_PARAM_LONG(options)
	ZEND_PARSE_PARAMETERS_END();

	switch (fh_thread_start(FH_THIS(), options)) {
		case FH_START_OK:
			RETURN_TRUE;
		case FH_START_CONTEXT:
			FH_THROW(0, "fhreads has detected an attempt to start %s from an invalid context, the creating context must start %s",
				FH_THIS_NAME(), FH_THIS_NAME());
			break;
		case FH_START_TWICE:
			FH_THROW(0, "fhreads has detected an attempt to start %s (" ZEND_ULONG_FMT "), which has been previously started",
				FH_THIS_NAME(), FH_THIS_ID());
			break;
		case FH_START_RESOURCES:
			FH_THROW(EAGAIN, "fhreads has detected that the %s could not be started, the system lacks the necessary "
				"resources or the system-imposed limit would be exceeded", FH_THIS_NAME());
			break;
		case FH_START_FAILED:
			FH_THROW(0, "fhreads has detected that the %s could not be started because its environment could not be prepared", FH_THIS_NAME());
			break;
	}
}

static void fh_join_method(INTERNAL_FUNCTION_PARAMETERS) {
	ZEND_PARSE_PARAMETERS_NONE();
	switch (fh_thread_join(FH_THIS()->shared)) {
		case FH_JOIN_OK:
			RETURN_TRUE;
		case FH_JOIN_NOT_JOINABLE:
			RETURN_FALSE;
		case FH_JOIN_CONTEXT:
			FH_THROW(0, "fhreads has detected an attempt to shutdown %s (" ZEND_ULONG_FMT ") from an incorrect context",
				FH_THIS_NAME(), FH_THIS_ID());
	}
}

PHP_METHOD(Thread, join) {
	fh_join_method(INTERNAL_FUNCTION_PARAM_PASSTHRU);
}

PHP_METHOD(Thread, detach) {
	ZEND_PARSE_PARAMETERS_NONE();
	RETURN_BOOL(fh_thread_detach(FH_THIS()->shared));
}

PHP_METHOD(Thread, kill) {
	ZEND_PARSE_PARAMETERS_NONE();
	RETURN_BOOL(fh_thread_kill(FH_THIS()->shared));
}

PHP_METHOD(Thread, isStarted) {
	ZEND_PARSE_PARAMETERS_NONE();
	RETURN_BOOL(fh_thread_is_started(FH_THIS()->shared->thread));
}

PHP_METHOD(Thread, isJoined) {
	ZEND_PARSE_PARAMETERS_NONE();
	RETURN_BOOL(fh_thread_is_joined(FH_THIS()->shared->thread));
}

PHP_METHOD(Thread, getThreadId) {
	ZEND_PARSE_PARAMETERS_NONE();
	RETURN_LONG(FH_THIS_ID());
}

PHP_METHOD(Thread, getCreatorId) {
	ZEND_PARSE_PARAMETERS_NONE();
	RETURN_LONG(fh_thread_creator_id(FH_THIS()->shared->thread));
}

PHP_METHOD(Thread, getCurrentThreadId) {
	ZEND_PARSE_PARAMETERS_NONE();
	RETURN_LONG(fh_self());
}

PHP_METHOD(Thread, getCurrentThread) {
	ZEND_PARSE_PARAMETERS_NONE();
	fh_shared *s = fh_thread_current();
	zend_object *obj = s ? fh_shared_handle(s) : NULL;
	if (obj) {
		RETURN_OBJ(obj);
	}
}

PHP_METHOD(Thread, globally) {
	zend_fcall_info fci;
	zend_fcall_info_cache fcc;
	zval result;

	ZEND_PARSE_PARAMETERS_START(1, -1)
		Z_PARAM_FUNC(fci, fcc)
		Z_PARAM_VARIADIC_WITH_NAMED(fci.params, fci.param_count, fci.named_params)
	ZEND_PARSE_PARAMETERS_END();

	ZVAL_UNDEF(&result);
	fci.retval = &result;
	if (zend_call_function(&fci, &fcc) == SUCCESS && !Z_ISUNDEF(result)) {
		if (Z_ISREF(result)) {
			zend_unwrap_reference(&result);
		}
		RETVAL_COPY_VALUE(&result);
	}
}
/* }}} */

/* {{{ Worker */
PHP_METHOD(Worker, stack) {
	zend_object *work;
	ZEND_PARSE_PARAMETERS_START(1, 1)
		Z_PARAM_OBJ_OF_CLASS(work, fh_ce_threaded)
	ZEND_PARSE_PARAMETERS_END();

	fh_shared *task = fh_from_obj(work)->shared;
	fh_class_publish(task->cls, work->ce);
	zend_long size = fh_worker_stack(FH_THIS()->shared, task, GC_REFCOUNT(work) == 1, USED_RET());
	if (size < 0) {
		FH_THROW(0, "fhreads has detected an attempt to stack onto %s (" ZEND_ULONG_FMT ") which has already been shutdown",
			FH_THIS_NAME(), FH_THIS_ID());
		RETURN_THROWS();
	}
	RETURN_LONG(size);
}

PHP_METHOD(Worker, unstack) {
	zend_object *work = NULL;
	ZEND_PARSE_PARAMETERS_START(0, 1)
		Z_PARAM_OPTIONAL
		Z_PARAM_OBJ_OF_CLASS_OR_NULL(work, fh_ce_threaded)
	ZEND_PARSE_PARAMETERS_END();
	RETURN_LONG(fh_worker_unstack(FH_THIS()->shared, work ? fh_from_obj(work)->shared : NULL));
}

PHP_METHOD(Worker, getStacked) {
	ZEND_PARSE_PARAMETERS_NONE();
	RETURN_LONG(fh_worker_stacked(FH_THIS()->shared));
}

PHP_METHOD(Worker, isShutdown) {
	ZEND_PARSE_PARAMETERS_NONE();
	RETURN_BOOL(fh_thread_is_shutdown(FH_THIS()->shared->thread));
}

PHP_METHOD(Worker, isWorking) {
	ZEND_PARSE_PARAMETERS_NONE();
	RETURN_BOOL(fh_thread_is_working(FH_THIS()->shared->thread));
}

PHP_METHOD(Worker, shutdown) {
	fh_join_method(INTERNAL_FUNCTION_PARAM_PASSTHRU);
}

/* Asks the callback, or else the object's own collector(), about a task. */
static bool fh_collect_one(zend_object *collector, zend_fcall_info *fci, zend_fcall_info_cache *fcc, zval *task) {
	zval result;
	bool remove;

	ZVAL_UNDEF(&result);
	if (ZEND_FCI_INITIALIZED(*fci)) {
		fci->retval = &result;
		fci->params = task;
		fci->param_count = 1;
		zend_call_function(fci, fcc);
	} else if (collector) {
		zend_call_method_with_1_params(collector, collector->ce, NULL, "collector", &result, task);
	} else {
		zend_call_method_with_0_params(Z_OBJ_P(task), Z_OBJCE_P(task), NULL, "isgarbage", &result);
	}
	remove = !EG(exception) && zend_is_true(&result);
	zval_ptr_dtor(&result);
	return remove;
}

PHP_METHOD(Worker, collect) {
	fh_shared *worker = FH_THIS()->shared, *task;
	zend_fcall_info fci = empty_fcall_info;
	zend_fcall_info_cache fcc = empty_fcall_info_cache;

	ZEND_PARSE_PARAMETERS_START(0, 1)
		Z_PARAM_OPTIONAL
		Z_PARAM_FUNC_OR_NULL(fci, fcc)
	ZEND_PARSE_PARAMETERS_END();

	zend_long count = 0, size = 8;
	fh_shared **list = safe_emalloc(size, sizeof(*list), 0);
	while (!EG(exception) && (task = fh_worker_take_finished(worker))) {
		zval obj;
		zend_object *handle = fh_shared_handle(task);
		if (handle) {
			ZVAL_OBJ(&obj, handle);
			bool remove = fh_collect_one(Z_OBJ_P(ZEND_THIS), &fci, &fcc, &obj);
			OBJ_RELEASE(handle);
			if (remove) {
				fh_shared_release_slot(task);
				continue;
			}
		}
		if (count == size) {
			size *= 2;
			list = safe_erealloc(list, size, sizeof(*list), 0);
		}
		list[count++] = task;
	}
	for (zend_long i = 0; i < count; i++) {
		fh_worker_return_finished(worker, list[i]);
	}
	efree(list);
	RETURN_LONG(fh_worker_uncollected(worker));
}

PHP_METHOD(Worker, collector) {
	zend_object *task;
	ZEND_PARSE_PARAMETERS_START(1, 1)
		Z_PARAM_OBJ_OF_CLASS(task, fh_ce_threaded)
	ZEND_PARSE_PARAMETERS_END();
	zend_call_method_with_0_params(task, task->ce, NULL, "isgarbage", return_value);
}
/* }}} */

/* {{{ Pool */
enum { FH_POOL_SIZE, FH_POOL_CLASS, FH_POOL_WORKERS, FH_POOL_WORK, FH_POOL_CTOR, FH_POOL_LAST };

static zval *fh_pool_prop(zval *pool, int index) {
	zval *prop = OBJ_PROP_NUM(Z_OBJ_P(pool), index);
	ZVAL_DEREF(prop);
	return prop;
}

static HashTable *fh_pool_array(zval *pool, int index) {
	zval *prop = fh_pool_prop(pool, index);
	if (Z_TYPE_P(prop) != IS_ARRAY) {
		zval_ptr_dtor(prop);
		array_init(prop);
	}
	SEPARATE_ARRAY(prop);
	return Z_ARRVAL_P(prop);
}

PHP_METHOD(Pool, __construct) {
	zend_long size;
	zend_class_entry *ce = fh_ce_worker;
	zval *ctor = NULL;

	ZEND_PARSE_PARAMETERS_START(1, 3)
		Z_PARAM_LONG(size)
		Z_PARAM_OPTIONAL
		Z_PARAM_CLASS_OR_NULL(ce)
		Z_PARAM_ARRAY(ctor)
	ZEND_PARSE_PARAMETERS_END();

	if (!ce) {
		ce = fh_ce_worker;
	}
	if (!instanceof_function(ce, fh_ce_worker)) {
		zend_throw_exception_ex(NULL, 0, "The class provided (%s) does not extend Worker", ZSTR_VAL(ce->name));
		RETURN_THROWS();
	}
	zend_object *obj = Z_OBJ_P(ZEND_THIS);
	zend_update_property_long(fh_ce_pool, obj, ZEND_STRL("size"), size);
	zend_update_property_str(fh_ce_pool, obj, ZEND_STRL("class"), ce->name);
	if (ctor) {
		zend_update_property(fh_ce_pool, obj, ZEND_STRL("ctor"), ctor);
	}
}

static void fh_pool_stop(zval *worker) {
	ZVAL_DEREF(worker);
	if (Z_TYPE_P(worker) == IS_OBJECT) {
		zval result;
		ZVAL_UNDEF(&result);
		zend_call_method_with_0_params(Z_OBJ_P(worker), Z_OBJCE_P(worker), NULL, "shutdown", &result);
		zval_ptr_dtor(&result);
	}
}

PHP_METHOD(Pool, resize) {
	zend_long size;
	ZEND_PARSE_PARAMETERS_START(1, 1)
		Z_PARAM_LONG(size)
	ZEND_PARSE_PARAMETERS_END();

	if (size < 0) {
		zend_argument_value_error(1, "must be greater than or equal to 0");
		RETURN_THROWS();
	}
	HashTable *workers = fh_pool_array(ZEND_THIS, FH_POOL_WORKERS);
	while (zend_hash_num_elements(workers) > size && !EG(exception)) {
		zend_ulong last = zend_hash_num_elements(workers) - 1;
		zval worker, *slot = zend_hash_index_find(workers, last);
		if (!slot) {
			break;
		}
		ZVAL_COPY(&worker, slot);
		zend_hash_index_del(workers, last);
		workers->nNextFreeElement = last;
		fh_pool_stop(&worker);
		zval_ptr_dtor(&worker);
		workers = fh_pool_array(ZEND_THIS, FH_POOL_WORKERS);
	}
	zval *prop = fh_pool_prop(ZEND_THIS, FH_POOL_SIZE);
	zval_ptr_dtor(prop);
	ZVAL_LONG(prop, size);
}

/* Stacks the task and keeps a reference to it for collect(). */
static bool fh_pool_give(zval *pool, zval *worker, zval *task) {
	zval result, selected;

	ZVAL_DEREF(worker);
	if (Z_TYPE_P(worker) != IS_OBJECT || !instanceof_function(Z_OBJCE_P(worker), fh_ce_worker)) {
		FH_THROW(0, "the selected element of the Pool is not a Worker");
		return false;
	}
	Z_ADDREF_P(task);
	zend_hash_next_index_insert(fh_pool_array(pool, FH_POOL_WORK), task);
	ZVAL_COPY(&selected, worker);
	ZVAL_UNDEF(&result);
	zend_call_method_with_1_params(Z_OBJ(selected), Z_OBJCE(selected), NULL, "stack", &result, task);
	zval_ptr_dtor(&result);
	zval_ptr_dtor(&selected);
	return !EG(exception);
}

static zval *fh_pool_spawn(zval *pool, zend_long index) {
	zval *name = fh_pool_prop(pool, FH_POOL_CLASS), *ctor = fh_pool_prop(pool, FH_POOL_CTOR), worker, result;
	if (Z_TYPE_P(name) != IS_STRING) {
		FH_THROW(0, "this Pool has not been initialized properly, Worker class not valid");
		return NULL;
	}
	zend_class_entry *ce = zend_lookup_class(Z_STR_P(name));
	if (!ce) {
		if (!EG(exception)) {
			FH_THROW(0, "this Pool has not been initialized properly, the Worker class %s could not be found", Z_STRVAL_P(name));
		}
		return NULL;
	}
	if (object_init_ex(&worker, ce) != SUCCESS) {
		return NULL;
	}
	if (ce->constructor) {
		ZVAL_UNDEF(&result);
		zend_call_known_function(ce->constructor, Z_OBJ(worker), ce, &result, 0, NULL,
			Z_TYPE_P(ctor) == IS_ARRAY ? Z_ARRVAL_P(ctor) : NULL);
		zval_ptr_dtor(&result);
	}
	if (!EG(exception)) {
		ZVAL_UNDEF(&result);
		zend_call_method_with_0_params(Z_OBJ(worker), ce, NULL, "start", &result);
		zval_ptr_dtor(&result);
	}
	if (EG(exception)) {
		zval_ptr_dtor(&worker);
		return NULL;
	}
	return zend_hash_index_update(fh_pool_array(pool, FH_POOL_WORKERS), index, &worker);
}

PHP_METHOD(Pool, submit) {
	zval *task;
	ZEND_PARSE_PARAMETERS_START(1, 1)
		Z_PARAM_OBJECT_OF_CLASS(task, fh_ce_threaded)
	ZEND_PARSE_PARAMETERS_END();

	zend_long last = zval_get_long(fh_pool_prop(ZEND_THIS, FH_POOL_LAST));
	if (last >= zval_get_long(fh_pool_prop(ZEND_THIS, FH_POOL_SIZE))) {
		last = 0;
	}
	zval *worker = zend_hash_index_find(fh_pool_array(ZEND_THIS, FH_POOL_WORKERS), last);
	if (!worker && !(worker = fh_pool_spawn(ZEND_THIS, last))) {
		RETURN_THROWS();
	}
	if (!fh_pool_give(ZEND_THIS, worker, task)) {
		RETURN_THROWS();
	}
	zval *prop = fh_pool_prop(ZEND_THIS, FH_POOL_LAST);
	zval_ptr_dtor(prop);
	ZVAL_LONG(prop, last + 1);
	RETURN_LONG(last);
}

PHP_METHOD(Pool, submitTo) {
	zval *task;
	zend_long index;
	ZEND_PARSE_PARAMETERS_START(2, 2)
		Z_PARAM_LONG(index)
		Z_PARAM_OBJECT_OF_CLASS(task, fh_ce_threaded)
	ZEND_PARSE_PARAMETERS_END();

	zval *worker = zend_hash_index_find(fh_pool_array(ZEND_THIS, FH_POOL_WORKERS), index);
	if (!worker) {
		zend_throw_exception_ex(NULL, 0, "The selected worker (" ZEND_LONG_FMT ") does not exist", index);
		RETURN_THROWS();
	}
	if (!fh_pool_give(ZEND_THIS, worker, task)) {
		RETURN_THROWS();
	}
	RETURN_LONG(index);
}

PHP_METHOD(Pool, collect) {
	zend_fcall_info fci = empty_fcall_info;
	zend_fcall_info_cache fcc = empty_fcall_info_cache;
	zend_ulong index;
	zval *slot;

	ZEND_PARSE_PARAMETERS_START(0, 1)
		Z_PARAM_OPTIONAL
		Z_PARAM_FUNC_OR_NULL(fci, fcc)
	ZEND_PARSE_PARAMETERS_END();

	/* Work on a copy: the collector may submit new tasks. */
	zval work;
	ZVAL_ARR(&work, zend_array_dup(fh_pool_array(ZEND_THIS, FH_POOL_WORK)));
	ZEND_HASH_FOREACH_NUM_KEY_VAL(Z_ARRVAL(work), index, slot) {
		if (Z_TYPE_P(slot) == IS_OBJECT && fh_collect_one(NULL, &fci, &fcc, slot)) {
			zend_hash_index_del(fh_pool_array(ZEND_THIS, FH_POOL_WORK), index);
		}
		if (EG(exception)) {
			break;
		}
	} ZEND_HASH_FOREACH_END();
	zval_ptr_dtor(&work);
	HashTable *left = fh_pool_array(ZEND_THIS, FH_POOL_WORK);
	if (!zend_hash_num_elements(left)) {
		zend_hash_clean(left);
	}
	RETURN_LONG(zend_hash_num_elements(left));
}

PHP_METHOD(Pool, shutdown) {
	zval workers, *prop, *worker;
	ZEND_PARSE_PARAMETERS_NONE();

	fh_pool_array(ZEND_THIS, FH_POOL_WORKERS);
	prop = fh_pool_prop(ZEND_THIS, FH_POOL_WORKERS);
	ZVAL_COPY_VALUE(&workers, prop);
	ZVAL_EMPTY_ARRAY(prop);
	ZEND_HASH_FOREACH_VAL(Z_ARRVAL(workers), worker) {
		if (!EG(exception)) {
			fh_pool_stop(worker);
		}
	} ZEND_HASH_FOREACH_END();
	zval_ptr_dtor(&workers);
}
/* }}} */

/* {{{ Mutex and Cond */
static void fh_handle_invalid(fh_handle_kind kind) {
	FH_THROW(EINVAL, "fhreads has detected that the variable passed is not a valid %s", kind == FH_HANDLE_MUTEX ? "mutex" : "condition");
}

static void fh_mutex_error(int rc, const char *action) {
	if (rc == EINVAL) {
		fh_handle_invalid(FH_HANDLE_MUTEX);
	} else if (rc == EDEADLK) {
		FH_THROW(rc, "fhreads has detected that the calling thread already owns the mutex");
	} else if (rc == EPERM) {
		FH_THROW(rc, "fhreads has detected that the calling thread does not own the mutex");
	} else if (rc == EBUSY) {
		FH_THROW(rc, "fhreads has detected that the mutex is locked");
	} else {
		FH_THROW(rc, "fhreads detected an internal error while %s mutex", action);
	}
}

#define FH_HANDLE_PARAM(name) \
	zend_long name; \
	ZEND_PARSE_PARAMETERS_START(1, 1) \
		Z_PARAM_LONG(name) \
	ZEND_PARSE_PARAMETERS_END()

PHP_METHOD(Mutex, create) {
	bool lock = false;
	ZEND_PARSE_PARAMETERS_START(0, 1)
		Z_PARAM_OPTIONAL
		Z_PARAM_BOOL(lock)
	ZEND_PARSE_PARAMETERS_END();

	zend_long handle = fh_handle_create(FH_HANDLE_MUTEX);
	if (!handle) {
		FH_THROW(EAGAIN, "fhreads detected that the system lacks the necessary resources to initialise another mutex");
		RETURN_THROWS();
	}
	if (lock) {
		fh_handle_lock(handle, false);
	}
	RETURN_LONG(handle);
}

PHP_METHOD(Mutex, lock) {
	FH_HANDLE_PARAM(handle);
	int rc = fh_handle_lock(handle, false);
	if (rc) {
		fh_mutex_error(rc, "locking");
		RETURN_THROWS();
	}
	RETURN_TRUE;
}

PHP_METHOD(Mutex, trylock) {
	FH_HANDLE_PARAM(handle);
	int rc = fh_handle_lock(handle, true);
	if (rc && rc != EBUSY && rc != EDEADLK) {
		fh_mutex_error(rc, "trying to lock");
		RETURN_THROWS();
	}
	RETURN_BOOL(rc == 0);
}

static bool fh_handle_free(zend_long handle, fh_handle_kind kind) {
	int rc = fh_handle_destroy(handle, kind);
	if (rc == EINVAL) {
		fh_handle_invalid(kind);
	} else if (rc && kind == FH_HANDLE_COND) {
		FH_THROW(rc, "fhreads has detected that threads are waiting for the condition");
	} else if (rc) {
		fh_mutex_error(rc, "destroying");
	}
	return rc == 0;
}

PHP_METHOD(Mutex, unlock) {
	zend_long handle;
	bool destroy = false;
	ZEND_PARSE_PARAMETERS_START(1, 2)
		Z_PARAM_LONG(handle)
		Z_PARAM_OPTIONAL
		Z_PARAM_BOOL(destroy)
	ZEND_PARSE_PARAMETERS_END();

	int rc = fh_handle_unlock(handle);
	if (rc) {
		fh_mutex_error(rc, "unlocking");
		RETURN_THROWS();
	}
	RETURN_BOOL(!destroy || fh_handle_free(handle, FH_HANDLE_MUTEX));
}

PHP_METHOD(Mutex, destroy) {
	FH_HANDLE_PARAM(handle);
	RETURN_BOOL(fh_handle_free(handle, FH_HANDLE_MUTEX));
}

PHP_METHOD(Cond, create) {
	ZEND_PARSE_PARAMETERS_NONE();
	zend_long handle = fh_handle_create(FH_HANDLE_COND);
	if (!handle) {
		FH_THROW(EAGAIN, "fhreads detected that the system lacks the necessary resources to initialise another condition");
		RETURN_THROWS();
	}
	RETURN_LONG(handle);
}

static void fh_cond_notify(INTERNAL_FUNCTION_PARAMETERS, bool all) {
	FH_HANDLE_PARAM(handle);
	int rc = fh_handle_signal(handle, all);
	if (rc == EINVAL) {
		fh_handle_invalid(FH_HANDLE_COND);
		RETURN_THROWS();
	}
	RETURN_BOOL(rc == 0);
}

PHP_METHOD(Cond, signal) {
	fh_cond_notify(INTERNAL_FUNCTION_PARAM_PASSTHRU, false);
}

PHP_METHOD(Cond, broadcast) {
	fh_cond_notify(INTERNAL_FUNCTION_PARAM_PASSTHRU, true);
}

PHP_METHOD(Cond, wait) {
	zend_long condition, handle, timeout = 0;
	ZEND_PARSE_PARAMETERS_START(2, 3)
		Z_PARAM_LONG(condition)
		Z_PARAM_LONG(handle)
		Z_PARAM_OPTIONAL
		Z_PARAM_LONG(timeout)
	ZEND_PARSE_PARAMETERS_END();

	int rc = fh_handle_wait(condition, handle, timeout);
	if (rc == EINVAL) {
		fh_handle_invalid(fh_handle_is_valid(condition, FH_HANDLE_COND) ? FH_HANDLE_MUTEX : FH_HANDLE_COND);
		RETURN_THROWS();
	} else if (rc == ETIMEDOUT) {
		FH_THROW(rc, "fhreads detected a timeout while waiting for condition");
		RETURN_THROWS();
	} else if (rc) {
		FH_THROW(rc, "fhreads detected an internal error while waiting for condition");
		RETURN_THROWS();
	}
	RETURN_TRUE;
}

PHP_METHOD(Cond, destroy) {
	FH_HANDLE_PARAM(handle);
	RETURN_BOOL(fh_handle_free(handle, FH_HANDLE_COND));
}
/* }}} */

/* {{{ Fhreads\Queue */
PHP_METHOD(Fhreads_Queue, __construct) {
	zend_long capacity = 0;
	ZEND_PARSE_PARAMETERS_START(0, 1)
		Z_PARAM_OPTIONAL
		Z_PARAM_LONG(capacity)
	ZEND_PARSE_PARAMETERS_END();
	if (capacity < 0) {
		zend_argument_value_error(1, "must be greater than or equal to 0");
		RETURN_THROWS();
	}
	fh_queue_set_capacity(FH_THIS()->shared, capacity);
}

PHP_METHOD(Fhreads_Queue, put) {
	zval *value;
	zend_long timeout = 0;
	bool unlimited = true;

	ZEND_PARSE_PARAMETERS_START(1, 2)
		Z_PARAM_ZVAL(value)
		Z_PARAM_OPTIONAL
		Z_PARAM_LONG_OR_NULL(timeout, unlimited)
	ZEND_PARSE_PARAMETERS_END();
	if (UNEXPECTED(Z_TYPE_P(value) == IS_NULL)) {
		zend_argument_value_error(1, "must not be null");
		RETURN_THROWS();
	}
	if (UNEXPECTED(timeout < 0)) {
		zend_argument_value_error(2, "must be null or greater than or equal to 0");
		RETURN_THROWS();
	}
	switch (fh_queue_put(FH_THIS(), value, !unlimited, timeout)) {
		case FH_PUT_OK:
			RETURN_TRUE;
		case FH_PUT_TIMEOUT:
			RETURN_FALSE;
		case FH_PUT_CLOSED:
			FH_THROW(0, "The queue is closed");
			break;
		case FH_PUT_FAILED:
			break;
	}
}

PHP_METHOD(Fhreads_Queue, take) {
	zend_long timeout = 0;
	bool unlimited = true;

	ZEND_PARSE_PARAMETERS_START(0, 1)
		Z_PARAM_OPTIONAL
		Z_PARAM_LONG_OR_NULL(timeout, unlimited)
	ZEND_PARSE_PARAMETERS_END();
	if (UNEXPECTED(timeout < 0)) {
		zend_argument_value_error(1, "must be null or greater than or equal to 0");
		RETURN_THROWS();
	}
	fh_queue_take(FH_THIS(), return_value, !unlimited, timeout);
}

PHP_METHOD(Fhreads_Queue, close) {
	ZEND_PARSE_PARAMETERS_NONE();
	fh_queue_close(FH_THIS()->shared);
}

/* }}} */

/* {{{ Fhreads\Atomic
 *
 * All operations are sequentially consistent, so that they can also be used to tell
 * other threads that something else is ready. */
#define FH_INTEGER() (&FH_THIS()->shared->integer)

PHP_METHOD(Fhreads_Atomic, __construct) {
	zend_long value = 0;
	ZEND_PARSE_PARAMETERS_START(0, 1)
		Z_PARAM_OPTIONAL
		Z_PARAM_LONG(value)
	ZEND_PARSE_PARAMETERS_END();
	atomic_store(FH_INTEGER(), value);
}

PHP_METHOD(Fhreads_Atomic, get) {
	ZEND_PARSE_PARAMETERS_NONE();
	RETURN_LONG(atomic_load(FH_INTEGER()));
}

PHP_METHOD(Fhreads_Atomic, set) {
	zend_long value;
	ZEND_PARSE_PARAMETERS_START(1, 1)
		Z_PARAM_LONG(value)
	ZEND_PARSE_PARAMETERS_END();
	atomic_store(FH_INTEGER(), value);
}

PHP_METHOD(Fhreads_Atomic, add) {
	zend_long by = 1;
	ZEND_PARSE_PARAMETERS_START(0, 1)
		Z_PARAM_OPTIONAL
		Z_PARAM_LONG(by)
	ZEND_PARSE_PARAMETERS_END();
	/* unsigned, because an overflow has to wrap around */
	RETURN_LONG((zend_long) ((zend_ulong) atomic_fetch_add(FH_INTEGER(), by) + (zend_ulong) by));
}

PHP_METHOD(Fhreads_Atomic, compareAndSet) {
	zend_long expected, value;
	ZEND_PARSE_PARAMETERS_START(2, 2)
		Z_PARAM_LONG(expected)
		Z_PARAM_LONG(value)
	ZEND_PARSE_PARAMETERS_END();
	int64_t current = expected;
	RETURN_BOOL(atomic_compare_exchange_strong(FH_INTEGER(), &current, value));
}
/* }}} */

/* {{{ arginfo. Return types are missing on purpose: existing code overrides these
 * methods with signatures of PHP 5. Parameter types do no harm there. */
ZEND_BEGIN_ARG_INFO_EX(arginfo_none, 0, 0, 0)
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_WITH_TENTATIVE_RETURN_TYPE_INFO_EX(arginfo_count, 0, 0, IS_LONG, 0)
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_WITH_TENTATIVE_RETURN_OBJ_INFO_EX(arginfo_iterator, 0, 0, Iterator, 0)
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_WITH_TENTATIVE_RETURN_TYPE_INFO_EX(arginfo_offset_get, 0, 1, IS_MIXED, 0)
	ZEND_ARG_TYPE_INFO(0, offset, IS_MIXED, 0)
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_WITH_TENTATIVE_RETURN_TYPE_INFO_EX(arginfo_offset_set, 0, 2, IS_VOID, 0)
	ZEND_ARG_TYPE_INFO(0, offset, IS_MIXED, 0)
	ZEND_ARG_TYPE_INFO(0, value, IS_MIXED, 0)
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_WITH_TENTATIVE_RETURN_TYPE_INFO_EX(arginfo_offset_exists, 0, 1, _IS_BOOL, 0)
	ZEND_ARG_TYPE_INFO(0, offset, IS_MIXED, 0)
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_WITH_TENTATIVE_RETURN_TYPE_INFO_EX(arginfo_offset_unset, 0, 1, IS_VOID, 0)
	ZEND_ARG_TYPE_INFO(0, offset, IS_MIXED, 0)
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_INFO_EX(arginfo_wait, 0, 0, 0)
	ZEND_ARG_TYPE_INFO_WITH_DEFAULT_VALUE(0, timeout, IS_LONG, 0, "0")
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_INFO_EX(arginfo_callable, 0, 0, 1)
	ZEND_ARG_TYPE_INFO(0, function, IS_CALLABLE, 0)
	ZEND_ARG_VARIADIC_TYPE_INFO(0, args, IS_MIXED, 0)
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_INFO_EX(arginfo_merge, 0, 0, 1)
	ZEND_ARG_TYPE_INFO(0, from, IS_MIXED, 0)
	ZEND_ARG_TYPE_INFO_WITH_DEFAULT_VALUE(0, overwrite, _IS_BOOL, 0, "true")
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_INFO_EX(arginfo_chunk, 0, 0, 1)
	ZEND_ARG_TYPE_INFO(0, size, IS_LONG, 0)
	ZEND_ARG_TYPE_INFO_WITH_DEFAULT_VALUE(0, preserve, _IS_BOOL, 0, "false")
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_INFO_EX(arginfo_extend, 0, 0, 1)
	ZEND_ARG_TYPE_INFO(0, class, IS_STRING, 0)
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_INFO_EX(arginfo_from, 0, 0, 1)
	ZEND_ARG_OBJ_INFO(0, run, Closure, 0)
	ZEND_ARG_OBJ_INFO_WITH_DEFAULT_VALUE(0, construct, Closure, 1, "null")
	ZEND_ARG_TYPE_INFO_WITH_DEFAULT_VALUE(0, args, IS_ARRAY, 0, "[]")
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_INFO_EX(arginfo_start, 0, 0, 0)
	ZEND_ARG_TYPE_INFO_WITH_DEFAULT_VALUE(0, options, IS_LONG, 0, "PTHREADS_INHERIT_ALL")
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_INFO_EX(arginfo_stack, 0, 0, 1)
	ZEND_ARG_OBJ_INFO(0, work, Threaded, 0)
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_INFO_EX(arginfo_unstack, 0, 0, 0)
	ZEND_ARG_OBJ_INFO_WITH_DEFAULT_VALUE(0, work, Threaded, 1, "null")
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_INFO_EX(arginfo_collect, 0, 0, 0)
	ZEND_ARG_TYPE_INFO_WITH_DEFAULT_VALUE(0, collector, IS_CALLABLE, 1, "null")
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_INFO_EX(arginfo_pool_construct, 0, 0, 1)
	ZEND_ARG_TYPE_INFO(0, size, IS_LONG, 0)
	ZEND_ARG_TYPE_INFO_WITH_DEFAULT_VALUE(0, class, IS_STRING, 1, "Worker::class")
	ZEND_ARG_TYPE_INFO_WITH_DEFAULT_VALUE(0, ctor, IS_ARRAY, 0, "[]")
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_INFO_EX(arginfo_size, 0, 0, 1)
	ZEND_ARG_TYPE_INFO(0, size, IS_LONG, 0)
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_INFO_EX(arginfo_task, 0, 0, 1)
	ZEND_ARG_OBJ_INFO(0, task, Threaded, 0)
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_INFO_EX(arginfo_submit_to, 0, 0, 2)
	ZEND_ARG_TYPE_INFO(0, worker, IS_LONG, 0)
	ZEND_ARG_OBJ_INFO(0, task, Threaded, 0)
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_INFO_EX(arginfo_mutex_create, 0, 0, 0)
	ZEND_ARG_TYPE_INFO_WITH_DEFAULT_VALUE(0, lock, _IS_BOOL, 0, "false")
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_INFO_EX(arginfo_mutex, 0, 0, 1)
	ZEND_ARG_TYPE_INFO(0, mutex, IS_LONG, 0)
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_INFO_EX(arginfo_mutex_unlock, 0, 0, 1)
	ZEND_ARG_TYPE_INFO(0, mutex, IS_LONG, 0)
	ZEND_ARG_TYPE_INFO_WITH_DEFAULT_VALUE(0, destroy, _IS_BOOL, 0, "false")
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_INFO_EX(arginfo_cond, 0, 0, 1)
	ZEND_ARG_TYPE_INFO(0, condition, IS_LONG, 0)
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_INFO_EX(arginfo_cond_wait, 0, 0, 2)
	ZEND_ARG_TYPE_INFO(0, condition, IS_LONG, 0)
	ZEND_ARG_TYPE_INFO(0, mutex, IS_LONG, 0)
	ZEND_ARG_TYPE_INFO_WITH_DEFAULT_VALUE(0, timeout, IS_LONG, 0, "0")
ZEND_END_ARG_INFO()
/* }}} */

/* {{{ method tables */
/* New classes, so with complete types. */
ZEND_BEGIN_ARG_INFO_EX(arginfo_queue_construct, 0, 0, 0)
	ZEND_ARG_TYPE_INFO_WITH_DEFAULT_VALUE(0, capacity, IS_LONG, 0, "0")
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_WITH_RETURN_TYPE_INFO_EX(arginfo_queue_put, 0, 1, _IS_BOOL, 0)
	ZEND_ARG_TYPE_INFO(0, value, IS_MIXED, 0)
	ZEND_ARG_TYPE_INFO_WITH_DEFAULT_VALUE(0, timeout, IS_LONG, 1, "null")
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_WITH_RETURN_TYPE_INFO_EX(arginfo_queue_take, 0, 0, IS_MIXED, 0)
	ZEND_ARG_TYPE_INFO_WITH_DEFAULT_VALUE(0, timeout, IS_LONG, 1, "null")
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_WITH_RETURN_TYPE_INFO_EX(arginfo_void, 0, 0, IS_VOID, 0)
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_INFO_EX(arginfo_atomic_construct, 0, 0, 0)
	ZEND_ARG_TYPE_INFO_WITH_DEFAULT_VALUE(0, value, IS_LONG, 0, "0")
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_WITH_RETURN_TYPE_INFO_EX(arginfo_atomic_get, 0, 0, IS_LONG, 0)
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_WITH_RETURN_TYPE_INFO_EX(arginfo_atomic_set, 0, 1, IS_VOID, 0)
	ZEND_ARG_TYPE_INFO(0, value, IS_LONG, 0)
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_WITH_RETURN_TYPE_INFO_EX(arginfo_atomic_add, 0, 0, IS_LONG, 0)
	ZEND_ARG_TYPE_INFO_WITH_DEFAULT_VALUE(0, by, IS_LONG, 0, "1")
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_WITH_RETURN_TYPE_INFO_EX(arginfo_atomic_cas, 0, 2, _IS_BOOL, 0)
	ZEND_ARG_TYPE_INFO(0, expected, IS_LONG, 0)
	ZEND_ARG_TYPE_INFO(0, new, IS_LONG, 0)
ZEND_END_ARG_INFO()

static const zend_function_entry fh_queue_methods[] = {
	PHP_ME(Fhreads_Queue, __construct, arginfo_queue_construct, ZEND_ACC_PUBLIC)
	PHP_ME(Fhreads_Queue, put, arginfo_queue_put, ZEND_ACC_PUBLIC)
	PHP_ME(Fhreads_Queue, take, arginfo_queue_take, ZEND_ACC_PUBLIC)
	PHP_ME(Fhreads_Queue, close, arginfo_void, ZEND_ACC_PUBLIC)
	PHP_FE_END
};

static const zend_function_entry fh_atomic_methods[] = {
	PHP_ME(Fhreads_Atomic, __construct, arginfo_atomic_construct, ZEND_ACC_PUBLIC)
	PHP_ME(Fhreads_Atomic, get, arginfo_atomic_get, ZEND_ACC_PUBLIC)
	PHP_ME(Fhreads_Atomic, set, arginfo_atomic_set, ZEND_ACC_PUBLIC)
	PHP_ME(Fhreads_Atomic, add, arginfo_atomic_add, ZEND_ACC_PUBLIC)
	PHP_ME(Fhreads_Atomic, compareAndSet, arginfo_atomic_cas, ZEND_ACC_PUBLIC)
	PHP_FE_END
};

static const zend_function_entry fh_threaded_methods[] = {
	PHP_ME(Threaded, run, arginfo_none, ZEND_ACC_PUBLIC)
	PHP_ME(Threaded, wait, arginfo_wait, ZEND_ACC_PUBLIC)
	PHP_ME(Threaded, notify, arginfo_none, ZEND_ACC_PUBLIC)
	PHP_ME(Threaded, notifyOne, arginfo_none, ZEND_ACC_PUBLIC)
	PHP_ME(Threaded, isRunning, arginfo_none, ZEND_ACC_PUBLIC)
	PHP_ME(Threaded, isWaiting, arginfo_none, ZEND_ACC_PUBLIC)
	PHP_ME(Threaded, isTerminated, arginfo_none, ZEND_ACC_PUBLIC)
	PHP_ME(Threaded, getTerminationInfo, arginfo_none, ZEND_ACC_PUBLIC)
	PHP_ME(Threaded, synchronized, arginfo_callable, ZEND_ACC_PUBLIC)
	PHP_ME(Threaded, lock, arginfo_none, ZEND_ACC_PUBLIC)
	PHP_ME(Threaded, unlock, arginfo_none, ZEND_ACC_PUBLIC)
	PHP_ME(Threaded, merge, arginfo_merge, ZEND_ACC_PUBLIC)
	PHP_ME(Threaded, shift, arginfo_none, ZEND_ACC_PUBLIC)
	PHP_ME(Threaded, chunk, arginfo_chunk, ZEND_ACC_PUBLIC)
	PHP_ME(Threaded, pop, arginfo_none, ZEND_ACC_PUBLIC)
	PHP_ME(Threaded, count, arginfo_count, ZEND_ACC_PUBLIC)
	PHP_ME(Threaded, isGarbage, arginfo_none, ZEND_ACC_PUBLIC)
	PHP_ME(Threaded, extend, arginfo_extend, ZEND_ACC_PUBLIC | ZEND_ACC_STATIC)
	PHP_ME(Threaded, from, arginfo_from, ZEND_ACC_PUBLIC | ZEND_ACC_STATIC)
	PHP_ME(Threaded, offsetGet, arginfo_offset_get, ZEND_ACC_PUBLIC)
	PHP_ME(Threaded, offsetSet, arginfo_offset_set, ZEND_ACC_PUBLIC)
	PHP_ME(Threaded, offsetExists, arginfo_offset_exists, ZEND_ACC_PUBLIC)
	PHP_ME(Threaded, offsetUnset, arginfo_offset_unset, ZEND_ACC_PUBLIC)
	PHP_ME(Threaded, getIterator, arginfo_iterator, ZEND_ACC_PUBLIC)
	PHP_FE_END
};

static const zend_function_entry fh_collectable_methods[] = {
	PHP_ME(Collectable, isGarbage, arginfo_none, ZEND_ACC_PUBLIC)
	PHP_ME(Collectable, setGarbage, arginfo_none, ZEND_ACC_PUBLIC)
	PHP_FE_END
};

static const zend_function_entry fh_thread_methods[] = {
	PHP_ME(Thread, start, arginfo_start, ZEND_ACC_PUBLIC)
	PHP_ME(Thread, join, arginfo_none, ZEND_ACC_PUBLIC)
	PHP_ME(Thread, detach, arginfo_none, ZEND_ACC_PUBLIC)
	PHP_ME(Thread, kill, arginfo_none, ZEND_ACC_PUBLIC)
	PHP_ME(Thread, isStarted, arginfo_none, ZEND_ACC_PUBLIC)
	PHP_ME(Thread, isJoined, arginfo_none, ZEND_ACC_PUBLIC)
	PHP_ME(Thread, getThreadId, arginfo_none, ZEND_ACC_PUBLIC)
	PHP_ME(Thread, getCreatorId, arginfo_none, ZEND_ACC_PUBLIC)
	PHP_ME(Thread, getCurrentThreadId, arginfo_none, ZEND_ACC_PUBLIC | ZEND_ACC_STATIC)
	PHP_ME(Thread, getCurrentThread, arginfo_none, ZEND_ACC_PUBLIC | ZEND_ACC_STATIC)
	PHP_ME(Thread, globally, arginfo_callable, ZEND_ACC_PUBLIC | ZEND_ACC_STATIC)
	PHP_FE_END
};

static const zend_function_entry fh_worker_methods[] = {
	PHP_ME(Worker, stack, arginfo_stack, ZEND_ACC_PUBLIC)
	PHP_ME(Worker, unstack, arginfo_unstack, ZEND_ACC_PUBLIC)
	PHP_ME(Worker, getStacked, arginfo_none, ZEND_ACC_PUBLIC)
	PHP_ME(Worker, isShutdown, arginfo_none, ZEND_ACC_PUBLIC)
	PHP_ME(Worker, isWorking, arginfo_none, ZEND_ACC_PUBLIC)
	PHP_ME(Worker, shutdown, arginfo_none, ZEND_ACC_PUBLIC)
	PHP_ME(Worker, collect, arginfo_collect, ZEND_ACC_PUBLIC)
	PHP_ME(Worker, collector, arginfo_stack, ZEND_ACC_PUBLIC)
	PHP_FE_END
};

static const zend_function_entry fh_pool_methods[] = {
	PHP_ME(Pool, __construct, arginfo_pool_construct, ZEND_ACC_PUBLIC)
	PHP_ME(Pool, resize, arginfo_size, ZEND_ACC_PUBLIC)
	PHP_ME(Pool, submit, arginfo_task, ZEND_ACC_PUBLIC)
	PHP_ME(Pool, submitTo, arginfo_submit_to, ZEND_ACC_PUBLIC)
	PHP_ME(Pool, collect, arginfo_collect, ZEND_ACC_PUBLIC)
	PHP_ME(Pool, shutdown, arginfo_none, ZEND_ACC_PUBLIC)
	PHP_FE_END
};

static const zend_function_entry fh_mutex_methods[] = {
	PHP_ME(Mutex, create, arginfo_mutex_create, ZEND_ACC_PUBLIC | ZEND_ACC_STATIC | ZEND_ACC_FINAL)
	PHP_ME(Mutex, lock, arginfo_mutex, ZEND_ACC_PUBLIC | ZEND_ACC_STATIC | ZEND_ACC_FINAL)
	PHP_ME(Mutex, trylock, arginfo_mutex, ZEND_ACC_PUBLIC | ZEND_ACC_STATIC | ZEND_ACC_FINAL)
	PHP_ME(Mutex, unlock, arginfo_mutex_unlock, ZEND_ACC_PUBLIC | ZEND_ACC_STATIC | ZEND_ACC_FINAL)
	PHP_ME(Mutex, destroy, arginfo_mutex, ZEND_ACC_PUBLIC | ZEND_ACC_STATIC | ZEND_ACC_FINAL)
	PHP_FE_END
};

static const zend_function_entry fh_cond_methods[] = {
	PHP_ME(Cond, create, arginfo_none, ZEND_ACC_PUBLIC | ZEND_ACC_STATIC | ZEND_ACC_FINAL)
	PHP_ME(Cond, signal, arginfo_cond, ZEND_ACC_PUBLIC | ZEND_ACC_STATIC | ZEND_ACC_FINAL)
	PHP_ME(Cond, broadcast, arginfo_cond, ZEND_ACC_PUBLIC | ZEND_ACC_STATIC | ZEND_ACC_FINAL)
	PHP_ME(Cond, wait, arginfo_cond_wait, ZEND_ACC_PUBLIC | ZEND_ACC_STATIC | ZEND_ACC_FINAL)
	PHP_ME(Cond, destroy, arginfo_cond, ZEND_ACC_PUBLIC | ZEND_ACC_STATIC | ZEND_ACC_FINAL)
	PHP_FE_END
};
/* }}} */

/* {{{ module */
static int (*fh_previous_gc)(void);

static int fh_collect_cycles(void) {
	int count = fh_previous_gc();
	if (FHG(active)) {
		count += (int) fh_gc_run(FH_GC_EXPLICIT);
	}
	return count;
}

static zend_class_entry *fh_register(const char *name, const zend_function_entry *methods, zend_class_entry *parent) {
	zend_class_entry ce;
	INIT_CLASS_ENTRY_EX(ce, name, strlen(name), methods);
	zend_class_entry *registered = zend_register_internal_class_ex(&ce, parent);
	if (parent || methods == fh_threaded_methods) {
		registered->create_object = fh_create_object;
		registered->default_object_handlers = &fh_handlers;
		registered->ce_flags |= ZEND_ACC_NOT_SERIALIZABLE;
	}
	return registered;
}

PHP_INI_BEGIN()
	STD_PHP_INI_ENTRY("fhreads.thread_cache", "32", PHP_INI_ALL, OnUpdateLongGEZero, thread_cache, zend_fhreads_globals, fhreads_globals)
PHP_INI_END()

static PHP_GINIT_FUNCTION(fhreads) {
#ifdef COMPILE_DL_FHREADS
	ZEND_TSRMLS_CACHE_UPDATE();
#endif
	memset(fhreads_globals, 0, sizeof(*fhreads_globals));
}

static PHP_MINIT_FUNCTION(fhreads) {
	REGISTER_INI_ENTRIES();

	fh_value_minit();
	fh_object_minit();
	fh_gc_minit();
	fh_thread_minit();

	fh_ce_threaded = fh_register("Threaded", fh_threaded_methods, NULL);
	fh_ce_threaded->get_iterator = fh_get_iterator;
	zend_class_implements(fh_ce_threaded, 3, zend_ce_countable, zend_ce_arrayaccess, zend_ce_aggregate);
	zend_register_class_alias("Stackable", fh_ce_threaded);

	fh_ce_volatile = fh_register("Volatile", NULL, fh_ce_threaded);
	fh_ce_collectable = fh_register("Collectable", fh_collectable_methods, fh_ce_threaded);
	zend_declare_property_bool(fh_ce_collectable, ZEND_STRL("garbage"), 0, ZEND_ACC_PROTECTED);
	fh_ce_thread = fh_register("Thread", fh_thread_methods, fh_ce_threaded);
	fh_ce_worker = fh_register("Worker", fh_worker_methods, fh_ce_thread);

	fh_ce_pool = fh_register("Pool", fh_pool_methods, NULL);
	fh_ce_pool->ce_flags |= ZEND_ACC_NOT_SERIALIZABLE;
	/* the order must match the FH_POOL_* constants */
	zend_declare_property_null(fh_ce_pool, ZEND_STRL("size"), ZEND_ACC_PROTECTED);
	zend_declare_property_null(fh_ce_pool, ZEND_STRL("class"), ZEND_ACC_PROTECTED);
	zend_declare_property_null(fh_ce_pool, ZEND_STRL("workers"), ZEND_ACC_PROTECTED);
	zend_declare_property_null(fh_ce_pool, ZEND_STRL("work"), ZEND_ACC_PROTECTED);
	zend_declare_property_null(fh_ce_pool, ZEND_STRL("ctor"), ZEND_ACC_PROTECTED);
	zend_declare_property_long(fh_ce_pool, ZEND_STRL("last"), 0, ZEND_ACC_PROTECTED);

	fh_ce_mutex = fh_register("Mutex", fh_mutex_methods, NULL);
	fh_ce_cond = fh_register("Cond", fh_cond_methods, NULL);
	fh_ce_mutex->ce_flags |= ZEND_ACC_FINAL | ZEND_ACC_EXPLICIT_ABSTRACT_CLASS;
	fh_ce_cond->ce_flags |= ZEND_ACC_FINAL | ZEND_ACC_EXPLICIT_ABSTRACT_CLASS;

	fh_ce_queue = fh_register("Fhreads\\Queue", fh_queue_methods, fh_ce_threaded);
	fh_ce_atomic = fh_register("Fhreads\\Atomic", fh_atomic_methods, fh_ce_threaded);
	fh_ce_queue->ce_flags |= ZEND_ACC_FINAL;
	fh_ce_atomic->ce_flags |= ZEND_ACC_FINAL;
	fh_ce_queue->default_object_handlers = fh_ce_atomic->default_object_handlers = &fh_sealed_handlers;

#define FH_CONSTANT(name, value) REGISTER_LONG_CONSTANT("PTHREADS_" name, value, CONST_PERSISTENT)
	FH_CONSTANT("INHERIT_ALL", FH_INHERIT_ALL);
	FH_CONSTANT("INHERIT_NONE", FH_INHERIT_NONE);
	FH_CONSTANT("INHERIT_INI", FH_INHERIT_INI);
	FH_CONSTANT("INHERIT_CONSTANTS", FH_INHERIT_CONSTANTS);
	FH_CONSTANT("INHERIT_FUNCTIONS", FH_INHERIT_FUNCTIONS);
	FH_CONSTANT("INHERIT_CLASSES", FH_INHERIT_CLASSES);
	FH_CONSTANT("INHERIT_INCLUDES", FH_INHERIT_INCLUDES);
	FH_CONSTANT("INHERIT_COMMENTS", FH_INHERIT_COMMENTS);
	FH_CONSTANT("ALLOW_HEADERS", FH_ALLOW_HEADERS);
	FH_CONSTANT("ALLOW_GLOBALS", FH_ALLOW_GLOBALS);
#undef FH_CONSTANT

	fh_previous_gc = gc_collect_cycles;
	gc_collect_cycles = fh_collect_cycles;
	return SUCCESS;
}

static PHP_MSHUTDOWN_FUNCTION(fhreads) {
	fh_thread_mshutdown();
	gc_collect_cycles = fh_previous_gc;
	fh_gc_mshutdown();
	fh_object_mshutdown();
	fh_handles_shutdown();
	fh_value_mshutdown();
	UNREGISTER_INI_ENTRIES();
	return SUCCESS;
}

static PHP_RINIT_FUNCTION(fhreads) {
#ifdef COMPILE_DL_FHREADS
	ZEND_TSRMLS_CACHE_UPDATE();
#endif
	zend_hash_init(&FHG(streams), 8, NULL, NULL, 1);
	fh_thread_activate();
	fh_object_activate();
	fh_copy_activate();
	FHG(active) = true;
	return SUCCESS;
}

/* User code has finished, its destructors were called, but code can still run. */
static PHP_RSHUTDOWN_FUNCTION(fhreads) {
	zend_try {
		fh_store_unlock_all(); /* our children may be waiting for them */
		fh_thread_deactivate();
	} zend_end_try();
	if (!CG(unclean_shutdown)) {
		zend_try {
			fh_object_sweep();
			if (!FHG(current)) {
				fh_gc_run(FH_GC_EXIT);
			}
		} zend_end_try();
	}
	FHG(active) = false;
	return SUCCESS;
}

/* All objects of the request are gone. */
static ZEND_MODULE_POST_ZEND_DEACTIVATE_D(fhreads) {
	fh_copy_deactivate();
	fh_object_deactivate();
	zend_hash_destroy(&FHG(streams));
	return SUCCESS;
}

static PHP_MINFO_FUNCTION(fhreads) {
	php_info_print_table_start();
	php_info_print_table_row(2, "fhreads support", "enabled");
	php_info_print_table_row(2, "Version", PHP_FHREADS_VERSION);
	php_info_print_table_row(2, "API", "pthreads v2");
	php_info_print_table_end();
	DISPLAY_INI_ENTRIES();
}

static const zend_module_dep fh_deps[] = {
	ZEND_MOD_REQUIRED("spl")
	ZEND_MOD_REQUIRED("standard")
	ZEND_MOD_OPTIONAL("sockets")
	ZEND_MOD_OPTIONAL("session")
	ZEND_MOD_OPTIONAL("openssl")
	ZEND_MOD_CONFLICTS("pthreads")
	ZEND_MOD_END
};

zend_module_entry fhreads_module_entry = {
	STANDARD_MODULE_HEADER_EX,
	NULL,
	fh_deps,
	"fhreads",
	NULL,
	PHP_MINIT(fhreads),
	PHP_MSHUTDOWN(fhreads),
	PHP_RINIT(fhreads),
	PHP_RSHUTDOWN(fhreads),
	PHP_MINFO(fhreads),
	PHP_FHREADS_VERSION,
	PHP_MODULE_GLOBALS(fhreads),
	PHP_GINIT(fhreads),
	NULL,
	ZEND_MODULE_POST_ZEND_DEACTIVATE_N(fhreads),
	STANDARD_MODULE_PROPERTIES_EX
};

#ifdef COMPILE_DL_FHREADS
ZEND_GET_MODULE(fhreads)
#endif
/* }}} */
