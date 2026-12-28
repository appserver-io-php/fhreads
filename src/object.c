/*
 * Shared objects: the property store, the per thread handles onto it and the
 * object handlers that connect both with the engine.
 */
#include "../php_fhreads.h"
#include "zend_attributes.h"
#include "zend_observer.h"

zend_object_handlers fh_handlers, fh_sealed_handlers;

static bool fh_strict_types(void) {
	const zend_execute_data *ex = EG(current_execute_data);
	return ex && ex->func && ZEND_CALL_USES_STRICT_TYPES(ex);
}

/* {{{ explicit locks (Threaded::lock()), a tiny parking lot */
#define FH_LOTS 64
static struct {
	pthread_mutex_t mutex;
	pthread_cond_t cond;
} fh_lots[FH_LOTS];

#define FH_LOT(s) (&fh_lots[((uintptr_t) (s) >> 6) % FH_LOTS])

static zend_always_inline bool fh_excl_blocked(fh_shared *s) {
	uint64_t owner = atomic_load_explicit(&s->excl_owner, memory_order_relaxed);
	return owner != 0 && owner != FHG(context);
}

/* Called with s->lock held, returns with s->lock held and no foreign owner. */
void fh_store_lock_contended(fh_shared *s) {
	if (s->queue) {
		fh_queue_gather(s);
		return;
	}
	if (!fh_excl_blocked(s)) {
		return;
	}
	fh_lock_release(&s->lock);
	pthread_mutex_lock(&FH_LOT(s)->mutex);
	for (;;) {
		fh_lock_acquire(&s->lock);
		if (!fh_excl_blocked(s)) {
			break;
		}
		fh_lock_release(&s->lock);
		pthread_cond_wait(&FH_LOT(s)->cond, &FH_LOT(s)->mutex);
	}
	pthread_mutex_unlock(&FH_LOT(s)->mutex);
}

bool fh_store_explicit_lock(fh_shared *s) {
	fh_store_lock(s);
	atomic_store_explicit(&s->excl_owner, FHG(context), memory_order_relaxed);
	atomic_store_explicit(&s->excl_used, true, memory_order_relaxed);
	bool first = s->excl_depth++ == 0;
	fh_store_unlock(s);
	if (first) {
		/* The list lets go of the object when this context ends. */
		fh_shared_addref(s);
		s->excl_next = FHG(locked);
		FHG(locked) = s;
	}
	return true;
}

bool fh_store_explicit_unlock(fh_shared *s) {
	bool wake = false, owned;

	fh_lock_acquire(&s->lock);
	owned = atomic_load_explicit(&s->excl_owner, memory_order_relaxed) == FHG(context);
	if (owned && --s->excl_depth == 0) {
		fh_shared **link = &FHG(locked);
		while (*link != s) {
			link = &(*link)->excl_next;
		}
		*link = s->excl_next;
		s->excl_next = NULL;
		atomic_store_explicit(&s->excl_owner, 0, memory_order_relaxed);
		wake = true;
	}
	fh_lock_release(&s->lock);
	if (wake) {
		/* Taking the mutex orders us after a waiter's check of the owner. */
		pthread_mutex_lock(&FH_LOT(s)->mutex);
		pthread_cond_broadcast(&FH_LOT(s)->cond);
		pthread_mutex_unlock(&FH_LOT(s)->mutex);
		fh_shared_release_slot(s);
	}
	return owned;
}

void fh_store_unlock_all(void) {
	fh_shared *s;
	while ((s = FHG(locked))) {
		s->excl_depth = 1;
		fh_store_explicit_unlock(s);
	}
}
/* }}} */

/* {{{ classes */
#define FH_CLASS_LOCAL_MIN 16

static bool fh_overrides(zend_class_entry *ce, const char *name, size_t len) {
	zend_function *fn = zend_hash_str_find_ptr(&ce->function_table, name, len);
	return fn && fn->type == ZEND_USER_FUNCTION;
}

static void fh_class_info_dtor(zval *zv) {
	fh_class_release(Z_PTR_P(zv));
}

fh_class *fh_class_of(zend_class_entry *ce) {
	fh_class *cls = zend_hash_index_find_ptr(&FHG(class_info), fh_ptr_key(ce));
	if (EXPECTED(cls)) {
		return cls;
	}

	cls = pecalloc(1, sizeof(*cls), 1);
	atomic_init(&cls->refs, 1);
	atomic_init(&cls->locals, 0);
	cls->name = zend_string_init(ZSTR_VAL(ce->name), ZSTR_LEN(ce->name), 1);
	cls->lc_name = zend_string_alloc(ZSTR_LEN(ce->name), 1);
	zend_str_tolower_copy(ZSTR_VAL(cls->lc_name), ZSTR_VAL(ce->name), ZSTR_LEN(ce->name));
	zend_string_hash_val(cls->lc_name);
	cls->ce = ce->type == ZEND_INTERNAL_CLASS ? ce : NULL;

	if (ce->destructor) {
		cls->flags |= FH_CLS_DESTRUCTOR;
	}
	if (fh_is_threaded_ce(ce)) {
		cls->flags |= FH_CLS_THREADED;
	}
#define FH_CHECK(flag, method) if (fh_overrides(ce, ZEND_STRL(method))) cls->flags |= flag
	FH_CHECK(FH_CLS_COUNT, "count");
	FH_CHECK(FH_CLS_OFFSET_GET, "offsetget");
	FH_CHECK(FH_CLS_OFFSET_SET, "offsetset");
	FH_CHECK(FH_CLS_OFFSET_HAS, "offsetexists");
	FH_CHECK(FH_CLS_OFFSET_UNSET, "offsetunset");
	FH_CHECK(FH_CLS_ITERATOR, "getiterator");
#undef FH_CHECK

	zend_hash_index_add_new_ptr(&FHG(class_info), fh_ptr_key(ce), cls);
	return cls;
}

void fh_class_associate(zend_class_entry *dst, fh_class *cls) {
	if (zend_hash_index_add_ptr(&FHG(class_info), fh_ptr_key(dst), cls)) {
		atomic_fetch_add_explicit(&cls->refs, 1, memory_order_relaxed);
	}
}

void fh_class_release(fh_class *cls) {
	if (atomic_fetch_sub_explicit(&cls->refs, 1, memory_order_acq_rel) != 1) {
		return;
	}
	fh_snapshot *snapshot = atomic_load_explicit(&cls->snapshot, memory_order_relaxed);
	if (snapshot) {
		fh_snapshot_free(snapshot);
	}
	HashTable *defaults = atomic_load_explicit(&cls->defaults, memory_order_relaxed);
	if (defaults) {
		zval *v;
		ZEND_HASH_FOREACH_VAL(defaults, v) {
			fh_value_free(v);
		} ZEND_HASH_FOREACH_END();
		zend_hash_destroy(defaults);
		free(defaults);
	}
	free(cls->name);
	free(cls->lc_name);
	free(cls);
}

void fh_class_publish(fh_class *cls, zend_class_entry *ce) {
	if (cls->ce || atomic_load_explicit(&cls->snapshot, memory_order_acquire)) {
		return;
	}
	fh_snapshot *snapshot = fh_snapshot_class(ce), *expected = NULL;
	if (!atomic_compare_exchange_strong_explicit(&cls->snapshot, &expected, snapshot, memory_order_acq_rel, memory_order_acquire)) {
		fh_snapshot_free(snapshot);
	}
}

/* Do both classes declare the same members? The engine relies on their types. The
 * properties of other than Threaded objects are restored by name like unserialize()
 * does, there it is enough that those both classes have are alike. */
static bool fh_same_members(const zend_class_entry *a, const zend_class_entry *b, bool all) {
	zend_property_info *x;
	zend_string *name;

	if (all && a->default_properties_count != b->default_properties_count) {
		return false;
	}
	ZEND_HASH_MAP_FOREACH_STR_KEY_PTR(&a->properties_info, name, x) {
		const uint32_t flags = ZEND_ACC_STATIC | ZEND_ACC_READONLY | ZEND_ACC_PPP_MASK | ZEND_ACC_VIRTUAL;
		const zend_property_info *y = zend_hash_find_ptr(&b->properties_info, name);
		if (!y && !all) {
			continue;
		}
		if (!y || (x->flags & flags) != (y->flags & flags) || ZEND_TYPE_IS_SET(x->type) != ZEND_TYPE_IS_SET(y->type)) {
			return false;
		}
		if (ZEND_TYPE_IS_SET(x->type)) {
			zend_string *s = zend_type_to_string(x->type), *t = zend_type_to_string(y->type);
			bool same = zend_string_equals_ci(s, t);
			zend_string_release(s);
			zend_string_release(t);
			if (!same) {
				return false;
			}
		}
	} ZEND_HASH_FOREACH_END();
	return true;
}

#define FH_CLASS_LOCAL(key) ((fh_class *) (uintptr_t) ((key) << 3))

static void fh_class_local_release(fh_class *cls) {
	atomic_fetch_sub_explicit(&cls->locals, 1, memory_order_relaxed);
	fh_class_release(cls);
}

/*
 * Every thread that declares a class on its own publishes one of its own. If such
 * threads come and go, a thread that lives longer and reads their objects would
 * keep all of them. So classes nobody but tables like this one refer to are let go.
 * Another thread may leave the class between both reads: then an entry is dropped
 * that is still of use, and the next object looks the class up again.
 */
static void fh_class_local_add(fh_class *cls, zend_class_entry *ce) {
	HashTable *table = &FHG(class_local);
	fh_class **unused = NULL;
	uint32_t count = 0;
	zend_ulong key;

	if (zend_hash_num_elements(table) >= FHG(class_local_max)) {
		unused = safe_emalloc(zend_hash_num_elements(table), sizeof(*unused), 0);
		ZEND_HASH_FOREACH_NUM_KEY(table, key) {
			fh_class *old = FH_CLASS_LOCAL(key);
			uint32_t locals = atomic_load_explicit(&old->locals, memory_order_acquire);
			if (atomic_load_explicit(&old->refs, memory_order_relaxed) <= locals) {
				zend_hash_index_del(table, key);
				unused[count++] = old;
			}
		} ZEND_HASH_FOREACH_END();
		FHG(class_local_max) = MAX(FH_CLASS_LOCAL_MIN, 2 * zend_hash_num_elements(table));
	}
	atomic_fetch_add_explicit(&cls->refs, 1, memory_order_relaxed);
	atomic_fetch_add_explicit(&cls->locals, 1, memory_order_release);
	zend_hash_index_add_new_ptr(table, fh_ptr_key(cls), ce);
	/* Last, static values of a class may have destructors. */
	if (unused) {
		while (count) {
			fh_class_local_release(unused[--count]);
		}
		efree(unused);
	}
}

zend_class_entry *fh_class_resolve(fh_class *cls) {
	if (cls->ce) {
		return cls->ce;
	}

	zend_class_entry *ce = zend_hash_index_find_ptr(&FHG(class_local), fh_ptr_key(cls));
	if (EXPECTED(ce)) {
		return ce;
	}

	fh_snapshot *snapshot = atomic_load_explicit(&cls->snapshot, memory_order_acquire);
	bool own = false, threaded = (cls->flags & FH_CLS_THREADED) != 0;
	ce = zend_hash_find_ptr(EG(class_table), cls->lc_name);
	if (!ce && !threaded) {
		/* Other objects used to be unserialized, so an application may count on its
		 * autoloader to provide another version of the class, e.g. a generated one. */
		zend_string *name = zend_string_init(ZSTR_VAL(cls->name), ZSTR_LEN(cls->name), 0);
		ce = zend_lookup_class(name);
		zend_string_release(name);
		if (EG(exception)) {
			return NULL;
		}
		/* The autoloader may have loaded such an object itself. */
		zend_class_entry *nested = zend_hash_index_find_ptr(&FHG(class_local), fh_ptr_key(cls));
		if (nested) {
			return nested;
		}
	}
	if (ce && (ce->ce_flags & ZEND_ACC_LINKED)) {
		const zend_class_entry *origin = snapshot ? fh_snapshot_ce(snapshot) : NULL;
		if (origin && !fh_same_members(origin, ce, threaded)) {
			zend_throw_exception_ex(spl_ce_RuntimeException, 0,
				"fhreads found a different class named %s in this thread", ZSTR_VAL(cls->name));
			return NULL;
		}
	} else {
		own = true;
		ce = snapshot ? fh_snapshot_declare_class(snapshot) : NULL;
		/* A static value of the class may have been one of its objects. */
		zend_class_entry *nested = zend_hash_index_find_ptr(&FHG(class_local), fh_ptr_key(cls));
		if (nested) {
			return nested;
		}
	}
	if (!ce) {
		if (!EG(exception)) {
			zend_throw_exception_ex(spl_ce_RuntimeException, 0,
				"fhreads cannot make class %s available in this thread", ZSTR_VAL(cls->name));
		}
		return NULL;
	}

	/* A class of the same name that this thread declared itself may have other
	 * default values, so its objects keep a description of their own. */
	if (own) {
		fh_class_associate(ce, cls);
	}
	fh_class_local_add(cls, ce);
	return ce;
}

/* Template of the store of a fresh object: declared members with defaults. */
static HashTable *fh_class_defaults(fh_class *cls, zend_class_entry *ce) {
	HashTable *defaults = atomic_load_explicit(&cls->defaults, memory_order_acquire);
	if (EXPECTED(defaults)) {
		return defaults;
	}

	defaults = malloc(sizeof(*defaults));
	zend_hash_init(defaults, ce->default_properties_count, NULL, NULL, 1);
	zend_hash_real_init_mixed(defaults);

	zval *table = CE_DEFAULT_PROPERTIES_TABLE(ce);
	for (int i = 0; i < ce->default_properties_count; i++) {
		const zend_property_info *info = ce->properties_info_table[i];
		if (!info || Z_ISUNDEF(table[i])) {
			continue;
		}
		zval value;
		if (!fh_value_save(&value, &table[i], true)) {
			ZVAL_NULL(&value);
		}
		zend_hash_add_new(defaults, fh_string_intern(info->name), &value);
	}

	HashTable *expected = NULL;
	if (!atomic_compare_exchange_strong_explicit(&cls->defaults, &expected, defaults, memory_order_acq_rel, memory_order_acquire)) {
		zval *v;
		ZEND_HASH_FOREACH_VAL(defaults, v) {
			fh_value_free(v);
		} ZEND_HASH_FOREACH_END();
		zend_hash_destroy(defaults);
		free(defaults);
		return expected;
	}
	return defaults;
}
/* }}} */

/* {{{ shared objects and handles */
static fh_shared *fh_shared_new(fh_class *cls) {
	fh_shared *s = pecalloc(1, sizeof(*s), 1);
	atomic_init(&s->refs, 1);
	fh_lock_init(&s->lock);
	atomic_init(&s->version, 1);
	atomic_fetch_add_explicit(&cls->refs, 1, memory_order_relaxed);
	s->cls = cls;
	return s;
}

static void fh_shared_set_queue(fh_shared *s, fh_queue *q) {
	s->queue = q;
	/* Everybody has to use fh_store_lock() and to go through its slow path. */
	atomic_init(&s->excl_owner, FH_EXCL_QUEUE);
	atomic_init(&s->excl_used, true);
}

/* No reference is left, so no lock is needed. A destructor may end in a fatal
 * error; then this is called again. */
static void fh_shared_free(fh_shared *s) {
	zval *v, value;
	if (s->queue) {
		fh_queue_gather(s);
	}
	ZEND_HASH_FOREACH_VAL(&s->props, v) {
		ZVAL_COPY_VALUE(&value, v);
		ZVAL_UNDEF(v);
		fh_value_free(&value);
	} ZEND_HASH_FOREACH_END();
	ZVAL_COPY_VALUE(&value, &s->run);
	ZVAL_UNDEF(&s->run);
	fh_value_free(&value);
	if (s->thread) {
		fh_worker_drop_tasks(s->thread);
	}
	zend_hash_destroy(&s->props);

	fh_monitor *monitor = atomic_load_explicit(&s->monitor, memory_order_relaxed);
	if (monitor) {
		fh_monitor_free(monitor);
	}
	if (s->thread) {
		fh_thread_free(s->thread);
	}
	if (s->queue) {
		fh_queue_free(s->queue);
	}
	if (s->error) {
		fh_error_free(s->error);
	}
	fh_class_release(s->cls);
	fh_lock_destroy(&s->lock);
	free(s);
}

static void fh_release_queued(void) {
	fh_shared *s = FHG(freeing);
	FHG(releasing) = true;
	do {
		if (s) {
			FHG(freeing) = s;
			fh_shared_free(s);
			FHG(freeing) = NULL;
		}
		if ((s = FHG(release_queue))) {
			FHG(release_queue) = s->next;
		}
	} while (s);
	FHG(releasing) = false;
}

void fh_release_recover(void) {
	do {
		zend_try {
			fh_release_queued();
		} zend_catch {
			FHG(releasing) = false;
		} zend_end_try();
	} while (FHG(freeing));
}

void fh_shared_release(fh_shared *s) {
	/* acq_rel instead of a separate fence, which ThreadSanitizer does not know */
	if (atomic_fetch_sub_explicit(&s->refs, 1, memory_order_acq_rel) != 1) {
		return;
	}

	if ((s->cls->flags & FH_CLS_DESTRUCTOR) && FHG(active)
	 && !atomic_load_explicit(&s->destructed, memory_order_relaxed)) {
		/* The last reference was a slot. The destructor needs a handle; dropping
		 * it brings us back here with the destructed flag set. */
		atomic_store_explicit(&s->refs, 1, memory_order_relaxed);
		zend_object *ex = EG(exception);
		zend_object *obj = fh_shared_handle(s);
		if (obj) {
			fh_shared_release(s);
			OBJ_RELEASE(obj);
			return;
		}
		if (!ex && EG(exception)) {
			zend_clear_exception();
		}
		/* The collector may have taken a reference meanwhile. */
		if (atomic_fetch_sub_explicit(&s->refs, 1, memory_order_acq_rel) != 1) {
			return;
		}
	}

	if (fh_gc_is_buffered(s)) {
		fh_gc_forget(s);
	}
	/* Long chains of objects must not recurse. */
	s->next = FHG(release_queue);
	FHG(release_queue) = s;
	if (FHG(releasing)) {
		return;
	}
	fh_release_queued();
}

fh_monitor *fh_shared_monitor(fh_shared *s) {
	fh_monitor *m = atomic_load_explicit(&s->monitor, memory_order_acquire);
	if (UNEXPECTED(!m)) {
		fh_monitor *fresh = fh_monitor_new();
		if (!fresh) {
			zend_error_noreturn(E_ERROR, "Out of memory");
		}
		if (atomic_compare_exchange_strong_explicit(&s->monitor, &m, fresh, memory_order_acq_rel, memory_order_acquire)) {
			m = fresh;
		} else {
			fh_monitor_free(fresh);
		}
	}
	return m;
}

/* Takes over one reference to s. */
static zend_object *fh_handle_new(zend_class_entry *ce, fh_shared *s) {
	fh_object *o = emalloc(sizeof(fh_object) + zend_object_properties_size(ce));
	o->shared = s;
	o->cache = NULL;
	o->cache_version = 0;
	o->miss_version = 0;
	o->context = 0;
	o->table_version = 0;
	o->detached = false;
	o->unlisted = false;
	o->lend = FHG(lend);
	zend_object_std_init(&o->std, ce);
	/* Classes from the file cache of OPcache have lost their default_object_handlers. */
	o->std.handlers = EXPECTED(ce->type == ZEND_USER_CLASS) ? &fh_handlers : ce->default_object_handlers;
	for (int i = 0; i < ce->default_properties_count; i++) {
		ZVAL_UNDEF(&o->std.properties_table[i]);
	}
	zend_hash_index_add_new_ptr(&FHG(handles), fh_ptr_key(s), &o->std);
	return &o->std;
}

zend_object *fh_create_object(zend_class_entry *ce) {
	fh_class *cls = fh_class_of(ce);
	HashTable *defaults = ce->default_properties_count ? fh_class_defaults(cls, ce) : NULL;
	fh_shared *s = fh_shared_new(cls);
	uint32_t count = defaults ? zend_hash_num_elements(defaults) : 0;

	atomic_init(&s->count, count);
	zend_hash_init(&s->props, count, NULL, NULL, 1);
	if (count) {
		zend_string *name;
		zval *v, copy;
		zend_hash_real_init_mixed(&s->props);
		ZEND_HASH_MAP_FOREACH_STR_KEY_VAL(defaults, name, v) {
			fh_value_dup(&copy, v);
			_zend_hash_append(&s->props, name, &copy);
		} ZEND_HASH_FOREACH_END();
	}
	if (instanceof_function(ce, fh_ce_thread)) {
		s->thread = fh_thread_new();
	} else if (ce == fh_ce_queue) {
		fh_shared_set_queue(s, fh_queue_new(NULL));
	}
	zend_object *obj = fh_handle_new(ce, s);
	fh_from_obj(obj)->context = FHG(context);
	return obj;
}

zend_object *fh_shared_handle(fh_shared *s) {
	zend_object *obj = zend_hash_index_find_ptr(&FHG(handles), fh_ptr_key(s));
	if (obj) {
		GC_ADDREF(obj);
		return obj;
	}
	zend_class_entry *ce = fh_class_resolve(s->cls);
	if (!ce) {
		return NULL;
	}
	if (UNEXPECTED(!fh_is_threaded_ce(ce))) {
		zend_throw_exception_ex(spl_ce_RuntimeException, 0,
			"fhreads found an unrelated class named %s in this thread", ZSTR_VAL(ce->name));
		return NULL;
	}
	/* Declaring the class may have created the handle, see fh_class_resolve(). */
	obj = zend_hash_index_find_ptr(&FHG(handles), fh_ptr_key(s));
	if (obj) {
		GC_ADDREF(obj);
		return obj;
	}
	fh_shared_addref(s);
	return fh_handle_new(ce, s);
}

/* Only an object that refers to others can be part of a cycle. */
static zend_always_inline bool fh_maybe_cycle(fh_shared *s) {
	return atomic_load_explicit(&s->compound, memory_order_relaxed)
		&& atomic_load_explicit(&s->refs, memory_order_relaxed) > 1;
}

bool fh_shared_leave(fh_shared *s) {
	if (fh_maybe_cycle(s)) {
		return fh_gc_leave(s);
	}
	uint32_t refs = atomic_load_explicit(&s->refs, memory_order_relaxed);
	while (refs > 1) {
		if (atomic_compare_exchange_weak_explicit(&s->refs, &refs, refs - 1, memory_order_acq_rel, memory_order_relaxed)) {
			return true;
		}
	}
	return false;
}

void fh_shared_release_slot(fh_shared *s) {
	if (fh_maybe_cycle(s) && fh_gc_leave(s)) {
		fh_gc_maybe_run(s);
	} else {
		fh_shared_release(s);
	}
}

/* Gives up the handle's reference unless it is the very last one. */
static bool fh_handle_detach(fh_object *o) {
	if (!fh_shared_leave(o->shared)) {
		return false;
	}
	o->detached = true;
	return true;
}

static void fh_dtor_obj(zend_object *obj) {
	fh_object *o = fh_from_obj(obj);
	fh_shared *s = o->shared;

	if (s->thread) {
		fh_thread_handle_dtor(o);
	}

	if (!(s->cls->flags & FH_CLS_DESTRUCTOR)) {
		return;
	}
	if (GC_REFCOUNT(obj) == 1) {
		/* This handle is going away for good. Unless it is the very last
		 * reference to the object, somebody else will run the destructor. */
		if (fh_maybe_cycle(s)) {
			fh_gc_maybe_run(s);
		}
		/* The collector may have run a destructor that got hold of this handle. */
		if (GC_REFCOUNT(obj) > 1 || o->detached || fh_handle_detach(o)) {
			return;
		}
	} else if (atomic_load_explicit(&s->refs, memory_order_acquire) != 1) {
		return;
	}
	if (!atomic_exchange_explicit(&s->destructed, true, memory_order_acq_rel)) {
		zend_objects_destroy_object(obj);
	}
}

static void fh_free_obj(zend_object *obj) {
	fh_object *o = fh_from_obj(obj);
	fh_shared *s = o->shared;

	if (!o->unlisted) {
		zend_hash_index_del(&FHG(handles), fh_ptr_key(s));
	}
	HashTable *cache = o->cache;
	o->cache = NULL;
	o->cache_version = 0;
	zend_object_std_dtor(obj);
	if (cache) {
		zend_array_release(cache);
	}
	if (!o->detached) {
		fh_shared_release_slot(s);
	}
}

static zend_object *fh_clone_obj(zend_object *old) {
	fh_shared *from = fh_from_obj(old)->shared;
	fh_shared *s = fh_shared_new(from->cls);
	zend_ulong h;
	zend_string *key;
	zval *v, copy;

	fh_store_lock(from);
	atomic_init(&s->count, zend_hash_num_elements(&from->props));
	zend_hash_init(&s->props, zend_hash_num_elements(&from->props), NULL, NULL, 1);
	ZEND_HASH_FOREACH_KEY_VAL(&from->props, h, key, v) {
		fh_value_dup(&copy, v);
		if (key) {
			key = fh_string_save(key);
			zend_hash_add_new(&s->props, key, &copy);
			zend_string_release_ex(key, 1);
		} else {
			zend_hash_index_add_new(&s->props, h, &copy);
		}
	} ZEND_HASH_FOREACH_END();
	if (from->queue) {
		fh_shared_set_queue(s, fh_queue_new(from->queue));
	}
	fh_store_unlock(from);

	if (from->thread) {
		s->thread = fh_thread_new();
	}
	atomic_init(&s->integer, atomic_load(&from->integer));
	fh_value_dup(&s->run, &from->run);
	atomic_store_explicit(&s->compound, atomic_load_explicit(&from->compound, memory_order_relaxed), memory_order_relaxed);
	zend_object *obj = fh_handle_new(old->ce, s);
	fh_from_obj(obj)->context = FHG(context);
	if (old->ce->clone) {
		GC_ADDREF(obj);
		zend_call_known_instance_method_with_0_params(old->ce->clone, obj, NULL);
		OBJ_RELEASE(obj);
	}
	return obj;
}
/* }}} */

/* {{{ lookup of members */
static zend_always_inline zval *fh_find(HashTable *ht, const fh_key *key) {
	return key->str ? zend_hash_find(ht, key->str) : zend_hash_index_find(ht, key->h);
}

/* The same for a member whose position in the table is probably known. The hint may
 * be anything (another object, another table, a table that was rehashed): a bucket
 * with the right key is the right one, as keys are unique and deleted buckets have
 * none. */
static zend_always_inline zval *fh_find_hinted(HashTable *ht, const fh_key *key, uint32_t *hint) {
	uint32_t i = *hint;
	if (EXPECTED(i < ht->nNumUsed) && EXPECTED(!HT_IS_PACKED(ht))) {
		Bucket *p = &ht->arData[i];
		if (EXPECTED(p->key == key->str)
		 || (p->key && p->h == ZSTR_H(key->str) && zend_string_equal_content(p->key, key->str))) {
			return &p->val;
		}
	}
	zval *slot = zend_hash_find(ht, key->str);
	if (slot) {
		*hint = (uint32_t) ((Bucket *) slot - ht->arData);
	}
	return slot;
}

static zend_always_inline zval *fh_find_in_store(fh_shared *s, const fh_key *key) {
	return key->hints ? fh_find_hinted(&s->props, key, &key->hints->store) : fh_find(&s->props, key);
}

static zend_always_inline zval *fh_find_in_cache(fh_object *o, const fh_key *key) {
	return key->hints ? fh_find_hinted(o->cache, key, &key->hints->cache) : fh_find(o->cache, key);
}
/* }}} */

/* {{{ local cache
 *
 * The cache maps members to local values and is valid as a whole for exactly one
 * version of the store. It is only filled once two consecutive misses saw the
 * same version, so objects that others change all the time never pay for it. Own
 * modifications do not count, as the cache follows them. Without a cache
 * cache_version is 0, which no store ever has. */
#define FH_CACHE_KEEP 64 /* larger tables cost more to empty than to allocate */

static void fh_cache_drop(fh_object *o) {
	HashTable *cache = o->cache;
	if (cache && (zend_hash_num_elements(cache) || cache->nTableSize > FH_CACHE_KEEP)) {
		/* Destructors may run and use this object again. */
		o->cache = NULL;
		o->cache_version = 0;
		if (cache->nTableSize > FH_CACHE_KEEP) {
			zend_array_release(cache);
			return;
		}
		zend_hash_clean(cache);
		if (EXPECTED(!o->cache)) {
			o->cache = cache;
		} else {
			zend_array_release(cache);
		}
	}
}

static zend_always_inline bool fh_cache_is_valid(fh_object *o) {
	return o->cache_version == atomic_load_explicit(&o->shared->version, memory_order_acquire);
}

static zend_always_inline zval *fh_cache_find(fh_object *o, const fh_key *key) {
	return EXPECTED(fh_cache_is_valid(o)) ? fh_find_in_cache(o, key) : NULL;
}

static zend_never_inline void fh_cache_add(fh_object *o, const fh_key *key, zval *value, uint64_t version) {
	if (o->cache_version != version) {
		fh_cache_drop(o);
		if (!o->cache) {
			o->cache = zend_new_array(8);
		}
		o->cache_version = version;
	}
	if (key->str) {
		zend_hash_update(o->cache, key->str, value);
	} else {
		zend_hash_index_update(o->cache, key->h, value);
	}
	Z_TRY_ADDREF_P(value);
}

/* The engine calls the user's error handler in the middle of modifying a string in place,
 * see "twins" in value.c. */
static void fh_error_raised(int type, zend_string *file, uint32_t line, zend_string *message) {
	if (FHG(active) && Z_TYPE(EG(user_error_handler)) != IS_UNDEF) { /* else none is called */
		FHG(error_frame) = EG(current_execute_data);
	}
}

/* May also return true some time after the handler. */
static zend_always_inline bool fh_in_error_handler(void) {
	if (EXPECTED(!FHG(error_frame))) {
		return false;
	}
	if (FHG(error_frame) == EG(current_execute_data)) {
		FHG(error_frame) = NULL; /* the code with the error goes on */
		return false;
	}
	return true;
}

/* Follows an own modification that moved the store from version to version + 1. */
static zend_always_inline void fh_cache_written(fh_object *o, const fh_key *key, zval *value, uint64_t version) {
	if (o->miss_version == version) {
		o->miss_version = version + 1;
	}
	if (o->cache_version != version) {
		return;
	}
	o->cache_version = version + 1;

	zval *cached = fh_find_in_cache(o, key);
	if (!cached) {
		return;
	}
	zval old;
	if (value && ((Z_TYPE_P(value) <= IS_STRING && !(Z_REFCOUNTED_P(value) && fh_in_error_handler())) || Z_TYPE_P(value) == IS_RESOURCE
	 || (Z_TYPE_P(value) == IS_OBJECT && fh_is_threaded_ce(Z_OBJCE_P(value))))) {
		ZVAL_COPY_VALUE(&old, cached);
		ZVAL_COPY(cached, value);
	} else {
		/* What other threads see of arrays and plain objects is a copy without
		 * references, and a string may be about to change: load it like everybody else. */
		ZVAL_COPY(&old, cached);
		if (key->str) {
			zend_hash_del(o->cache, key->str);
		} else {
			zend_hash_index_del(o->cache, key->h);
		}
	}
	i_zval_ptr_dtor(&old);
}
/* }}} */

/* {{{ store */
static zend_always_inline uint64_t fh_version(fh_shared *s) {
	return atomic_load_explicit(&s->version, memory_order_relaxed);
}

/* Publishes a modification, returns the version before it. Who sees the new count
 * also sees the new version, so its cache cannot return anything older. */
static zend_always_inline uint64_t fh_bump(fh_shared *s) {
	uint64_t version = fh_version(s);
	atomic_store_explicit(&s->version, version + 1, memory_order_release);
	atomic_store_explicit(&s->count, zend_hash_num_elements(&s->props), memory_order_release);
	return version;
}

/* Inserts a new member; the store lock is held. */
static void fh_insert(HashTable *ht, const fh_key *key, zval *value) {
	if (!key->str) {
		zend_hash_index_add_new(ht, key->h, value);
		if (HT_IS_PACKED(ht) && key->h < ht->nInternalPointer) {
			ht->nInternalPointer = (uint32_t) key->h; /* see fh_first() */
		}
	} else if (key->info) {
		zend_hash_add_new(ht, fh_string_intern(key->str), value);
	} else {
		zend_string *str = fh_string_save(key->str);
		zend_hash_add_new(ht, str, value);
		zend_string_release_ex(str, 1);
	}
}

static zend_never_inline bool fh_store_load(fh_object *o, const fh_key *key, zval *rv) {
	fh_shared *s = o->shared;
	zval *slot, tmp;
	uint64_t version;

	fh_store_lock(s);
	slot = fh_find_in_store(s, key);
	version = fh_version(s);
	if (!slot) {
		fh_store_unlock(s);
		ZVAL_UNDEF(rv);
		return false;
	}
	if (fh_value_is_scalar(slot)) {
		ZVAL_COPY_VALUE(rv, slot);
		fh_store_unlock(s);
	} else if (Z_TYPE_P(slot) <= IS_ARRAY && fh_twin_load(rv, slot)) {
		fh_store_unlock(s);
	} else {
		fh_value_dup(&tmp, slot);
		fh_store_unlock(s);
		bool loaded = fh_value_load(rv, &tmp), cacheable = fh_value_is_cacheable(&tmp);
		fh_value_free(&tmp);
		if (UNEXPECTED(!loaded)) {
			return true; /* null, exception pending */
		}
		if (!cacheable) {
			return true;
		}
	}

	if (version == o->miss_version || version == o->cache_version) {
		fh_cache_add(o, key, rv, version);
	} else {
		o->miss_version = version;
	}
	return true;
}

/* Loads a member into rv. Returns false if there is none; then rv is undef. */
static zend_always_inline bool fh_store_read(fh_object *o, const fh_key *key, zval *rv) {
	zval *cached = fh_cache_find(o, key);
	if (EXPECTED(cached)) {
		ZVAL_COPY(rv, cached);
		return true;
	}
	return fh_store_load(o, key, rv);
}

/* Keeps a value that a handler returns by address. The last thing to do, as the
 * release of what was kept before may run user code. */
static zval *fh_keep(zval *value) {
	while (!Z_ISUNDEF(FHG(written))) {
		zval old;
		ZVAL_COPY_VALUE(&old, &FHG(written));
		ZVAL_UNDEF(&FHG(written));
		zval_ptr_dtor(&old);
	}
	ZVAL_COPY_VALUE(&FHG(written), value);
	return &FHG(written);
}

/* Does the engine look at the value of the current assignment to a property? */
static bool fh_is_result_used(void) {
	const zend_execute_data *ex = EG(current_execute_data);
	return ex && ex->func && ZEND_USER_CODE(ex->func->type)
		&& ex->opline->opcode == ZEND_ASSIGN_OBJ && ex->opline->result_type != IS_UNUSED;
}

/* Stores value, whose shared representation is stored. As the release of the old
 * value may run user code, nothing touches o after it. Even value may be gone then:
 * who needs it as the result of an assignment passes kept, which is set to a copy in
 * this case. */
static zend_always_inline bool fh_store_put(fh_object *o, const fh_key *key, zval *value, zval *stored, bool add_only, zval **kept) {
	fh_shared *s = o->shared;
	zval old;
	fh_key appended;
	uint64_t version;

	ZVAL_UNDEF(&old);
	fh_store_lock(s);
	if (!key) {
		appended.str = NULL;
		appended.info = NULL;
		appended.hints = NULL;
		appended.h = s->props.nNextFreeElement == ZEND_LONG_MIN ? 0 : s->props.nNextFreeElement;
		key = &appended;
		if (UNEXPECTED(!zend_hash_index_add(&s->props, appended.h, stored))) {
			fh_store_unlock(s);
			fh_value_free(stored);
			zend_throw_error(NULL, "Cannot add element to the array as the next element is already occupied");
			return true;
		}
	} else {
		zval *slot = fh_find_in_store(s, key);
		if (!slot) {
			fh_insert(&s->props, key, stored);
		} else if (add_only) {
			fh_store_unlock(s);
			fh_value_free(stored);
			return false;
		} else {
			ZVAL_COPY_VALUE(&old, slot);
			ZVAL_COPY_VALUE(slot, stored);
		}
	}
	version = fh_bump(s);
	fh_store_unlock(s);

	if (UNEXPECTED(Z_TYPE(old) > IS_STRING) && kept && fh_is_result_used()) {
		zval keep;
		ZVAL_COPY(&keep, value);
		fh_cache_written(o, key, value, version);
		fh_value_free(&old);
		*kept = fh_keep(&keep);
		return true;
	}
	fh_cache_written(o, key, value, version);
	if (!fh_value_is_scalar(&old)) {
		fh_value_free(&old);
	}
	return true;
}

bool fh_store_prepare(fh_shared *s, zval *value, zval *stored) {
	if (fh_value_is_scalar(value)) {
		ZVAL_COPY_VALUE(stored, value);
	} else if (!fh_value_save(stored, value, false)) {
		return false;
	} else if (Z_TYPE_P(stored) != IS_STRING && !atomic_load_explicit(&s->compound, memory_order_relaxed)) {
		atomic_store_explicit(&s->compound, true, memory_order_relaxed);
	}
	return true;
}

static bool fh_store_write_kept(fh_object *o, const fh_key *key, zval *value, bool add_only, zval **kept) {
	fh_shared *s = o->shared;
	zval stored;

	ZVAL_DEREF(value);
	if (!fh_store_prepare(s, value, &stored)) {
		return true; /* exception pending */
	}
	return fh_store_put(o, key, value, &stored, add_only, kept);
}

bool fh_store_write(fh_object *o, const fh_key *key, zval *value, bool add_only) {
	return fh_store_write_kept(o, key, value, add_only, NULL);
}

bool fh_store_delete(fh_object *o, const fh_key *key) {
	fh_shared *s = o->shared;
	zval old;
	uint64_t version;

	fh_store_lock(s);
	zval *slot = fh_find(&s->props, key);
	if (!slot) {
		fh_store_unlock(s);
		return false;
	}
	ZVAL_COPY_VALUE(&old, slot);
	if (key->str) {
		zend_hash_del(&s->props, key->str);
	} else {
		zend_hash_index_del(&s->props, key->h);
	}
	version = fh_bump(s);
	fh_store_unlock(s);

	fh_cache_written(o, key, NULL, version);
	fh_value_free(&old);
	return true;
}

/* The first live element. No live element ever precedes nInternalPointer:
 * remembering the position here makes shift() O(1), rehashing keeps it correct and
 * fh_insert() moves it back when it fills a hole of a packed table. */
static HashPosition fh_first(HashTable *ht) {
	ht->nInternalPointer = zend_hash_get_current_pos(ht);
	return ht->nInternalPointer;
}

static zend_always_inline void fh_member_free_key(fh_member *m) {
	if (m->key) {
		zend_string_release_ex(m->key, 1);
	}
}

/* Moves the live element at pos out of the store; the lock is held. The table is the
 * only owner of its keys. */
static void fh_member_take(fh_member *m, HashTable *ht, HashPosition pos) {
	if (HT_IS_PACKED(ht)) {
		zval *v = &ht->arPacked[pos];
		m->key = NULL;
		m->h = pos;
		ZVAL_COPY_VALUE(&m->value, v);
		zend_hash_packed_del_val(ht, v);
	} else {
		Bucket *p = &ht->arData[pos];
		m->key = p->key ? zend_string_copy(p->key) : NULL;
		m->h = p->h;
		ZVAL_COPY_VALUE(&m->value, &p->val);
		zend_hash_del_bucket(ht, p);
	}
}

uint64_t fh_store_take_locked(fh_shared *s, bool last, fh_member *m) {
	HashPosition pos;
	if (last) {
		zend_hash_internal_pointer_end_ex(&s->props, &pos);
	} else {
		pos = fh_first(&s->props);
	}
	fh_member_take(m, &s->props, pos);
	return fh_bump(s);
}

void fh_store_deliver(fh_object *o, fh_member *m, uint64_t version, zval *value) {
	fh_key k = { .str = m->key, .h = m->h, .info = NULL };
	if (fh_value_is_scalar(&m->value)) {
		ZVAL_COPY_VALUE(value, &m->value);
		fh_cache_written(o, &k, NULL, version);
	} else {
		fh_value_load(value, &m->value);
		fh_cache_written(o, &k, NULL, version);
		fh_value_free(&m->value);
	}
}

void fh_store_changed(fh_shared *s) {
	fh_bump(s);
}

bool fh_store_take(fh_object *o, bool last, zval *value, fh_key *key) {
	fh_shared *s = o->shared;
	fh_member m;

	fh_store_lock(s);
	if (zend_hash_num_elements(&s->props) == 0) {
		fh_store_unlock(s);
		ZVAL_NULL(value);
		return false;
	}
	uint64_t version = fh_store_take_locked(s, last, &m);
	fh_store_unlock(s);
	fh_store_deliver(o, &m, version, value);
	if (key) {
		key->str = m.key ? fh_string_load(m.key) : NULL;
		key->h = m.h;
	}
	fh_member_free_key(&m);
	return true;
}

/* Adds loaded members to a local array and frees them. */
static void fh_members_to_array(fh_member *members, uint32_t count, HashTable *ht, bool as_list) {
	for (uint32_t i = 0; i < count; i++) {
		fh_member *m = &members[i];
		zval value;
		if (EG(exception)) {
			ZVAL_NULL(&value);
		} else {
			fh_value_load(&value, &m->value);
		}
		fh_value_free(&m->value);
		if (as_list) {
			zend_hash_next_index_insert(ht, &value);
		} else if (m->key) {
			zend_string *key = fh_string_load(m->key);
			zend_hash_update(ht, key, &value);
			zend_string_release(key);
		} else {
			zend_hash_index_update(ht, m->h, &value);
		}
		fh_member_free_key(m);
	}
}

void fh_store_chunk(fh_object *o, zend_long size, bool preserve, zval *return_value) {
	fh_shared *s = o->shared;
	uint32_t count = 0;

	if (size <= 0) {
		array_init(return_value);
		return;
	}
	fh_store_lock(s);
	uint32_t max = zend_hash_num_elements(&s->props);
	if ((zend_ulong) size < max) {
		max = (uint32_t) size;
	}
	fh_member *members = pemalloc(sizeof(fh_member) * (max + 1), 1);
	while (count < max) {
		fh_member_take(&members[count++], &s->props, fh_first(&s->props));
	}
	if (count) {
		fh_bump(s);
	}
	fh_store_unlock(s);
	fh_cache_drop(o);

	array_init_size(return_value, count);
	fh_members_to_array(members, count, Z_ARRVAL_P(return_value), !preserve);
	free(members);
}

/* Copies all members, taking references only. */
static fh_member *fh_store_collect(fh_shared *s, uint32_t *count) {
	uint32_t n = 0;
	fh_store_lock(s);
	fh_member *members = pemalloc(sizeof(fh_member) * (zend_hash_num_elements(&s->props) + 1), 1);
	zend_string *key;
	zend_ulong h;
	zval *v;
	ZEND_HASH_FOREACH_KEY_VAL(&s->props, h, key, v) {
		fh_member *m = &members[n++];
		m->key = key ? fh_string_save(key) : NULL;
		m->h = h;
		fh_value_dup(&m->value, v);
	} ZEND_HASH_FOREACH_END();
	fh_store_unlock(s);
	*count = n;
	return members;
}

HashTable *fh_store_to_array(fh_object *o) {
	uint32_t count;
	fh_member *members = fh_store_collect(o->shared, &count);
	HashTable *ht = zend_new_array(count);
	zend_hash_real_init_mixed(ht);
	fh_members_to_array(members, count, ht, false);
	free(members);
	return ht;
}

uint32_t fh_store_count(fh_shared *s) {
	/* If the count comes from the middle of a lock() section, then the acquire makes
	 * excl_used visible, too. The owner would not do: he may be gone again by now. */
	uint32_t count = atomic_load_explicit(&s->count, memory_order_acquire);
	if (UNEXPECTED(atomic_load_explicit(&s->excl_used, memory_order_relaxed))) {
		fh_store_lock(s);
		count = zend_hash_num_elements(&s->props);
		fh_store_unlock(s);
	}
	return count;
}

static void fh_dim_key(zend_class_entry *ce, zend_string *str, fh_key *key);

static bool fh_store_has(fh_object *o, const fh_key *key, int check, bool *exists);

bool fh_store_merge(fh_object *o, zval *from, bool overwrite) {
	fh_shared *s = o->shared;
	zend_class_entry *ce = o->std.ce;
	bool threaded, object;
	HashTable *source;
	fh_member *members;
	uint32_t count = 0;

	ZVAL_DEREF(from);
	object = Z_TYPE_P(from) == IS_OBJECT;
	threaded = object && fh_is_threaded_ce(Z_OBJCE_P(from));
	if (threaded) {
		if (fh_from_obj(Z_OBJ_P(from))->shared == s) {
			return true;
		}
		if (!zend_hash_num_elements(&ce->properties_info)) {
			/* nothing to check, so the values need not become local */
			members = fh_store_collect(fh_from_obj(Z_OBJ_P(from))->shared, &count);
			goto store;
		}
		source = fh_store_to_array(fh_from_obj(Z_OBJ_P(from)));
	} else if (object) {
		source = zend_array_dup(zend_std_get_properties(Z_OBJ_P(from)));
	} else if (Z_TYPE_P(from) == IS_ARRAY) {
		source = Z_ARRVAL_P(from);
		GC_TRY_ADDREF(source);
	} else {
		return false;
	}

	zend_string *name;
	zend_ulong h;
	zval *v;
	members = pemalloc(sizeof(fh_member) * (zend_hash_num_elements(source) + 1), 1);
	ZEND_HASH_FOREACH_KEY_VAL(source, h, name, v) {
		fh_member *m = &members[count];
		fh_key key = { .str = NULL, .h = h, .info = NULL };
		zval value;
		bool exists, ok = true;

		m->key = NULL;
		m->h = h;
		if (name && object) {
			const char *class_name, *prop_name;
			size_t len;
			zend_unmangle_property_name_ex(name, &class_name, &prop_name, &len);
			m->key = zend_string_init(prop_name, len, 1);
		} else if (name) {
			m->key = fh_string_save(name);
		}
		if (m->key) {
			fh_dim_key(ce, m->key, &key);
		}
		if (fh_store_has(o, &key, ZEND_PROPERTY_EXISTS, &exists) && !overwrite) {
			fh_member_free_key(m);
			continue;
		}
		ZVAL_COPY_DEREF(&value, v);
		if (key.info && exists && (key.info->flags & ZEND_ACC_READONLY)) {
			zend_readonly_property_modification_error(key.info);
			ok = false;
		} else if (key.info && ZEND_TYPE_IS_SET(key.info->type)) {
			ok = zend_verify_property_type(key.info, &value, fh_strict_types());
		}
		ok = ok && fh_value_save(&m->value, &value, false);
		zval_ptr_dtor(&value);
		if (!ok) {
			fh_member_free_key(m);
			break;
		}
		count++;
	} ZEND_HASH_FOREACH_END();
	zend_array_release(source);

store:;
	bool failed = EG(exception) != NULL;
	bool changed = false;
	if (!failed) {
		fh_store_lock(s);
		for (uint32_t i = 0; i < count; i++) {
			fh_member *m = &members[i];
			fh_key key = { .str = NULL, .h = m->h, .info = NULL };
			if (m->key) {
				fh_dim_key(ce, m->key, &key);
			}
			zval *slot = fh_find(&s->props, &key);
			if (!slot) {
				fh_insert(&s->props, &key, &m->value);
				ZVAL_UNDEF(&m->value);
				changed = true;
			} else if (overwrite && !(key.info && (key.info->flags & ZEND_ACC_READONLY))) {
				zval tmp;
				ZVAL_COPY_VALUE(&tmp, slot);
				ZVAL_COPY_VALUE(slot, &m->value);
				ZVAL_COPY_VALUE(&m->value, &tmp);
				changed = true;
			}
		}
		if (changed) {
			atomic_store_explicit(&s->compound, true, memory_order_relaxed);
			fh_bump(s);
		}
		fh_store_unlock(s);
		if (changed) {
			fh_cache_drop(o); /* or old values would live on in there */
		}
	}
	for (uint32_t i = 0; i < count; i++) {
		fh_value_free(&members[i].value);
		fh_member_free_key(&members[i]);
	}
	free(members);
	return !failed;
}
/* }}} */

/* {{{ iteration
 *
 * foreach walks over the members the object had when the loop started. That
 * takes references only; values are converted one by one when they are reached. */
typedef struct {
	zend_object_iterator it;
	fh_member *members;
	uint32_t count, pos;
	zval value;
} fh_iterator;

static void fh_iterator_drop_value(fh_iterator *it) {
	zval value;
	ZVAL_COPY_VALUE(&value, &it->value);
	ZVAL_UNDEF(&it->value);
	zval_ptr_dtor(&value);
}

static void fh_iterator_clear(fh_iterator *it) {
	fh_member *members = it->members;
	it->members = NULL;
	if (members) {
		for (uint32_t i = 0; i < it->count; i++) {
			fh_value_free(&members[i].value);
			fh_member_free_key(&members[i]);
		}
		free(members);
	}
	it->count = it->pos = 0;
	fh_iterator_drop_value(it);
}

static void fh_iterator_dtor(zend_object_iterator *iter) {
	fh_iterator_clear((fh_iterator *) iter);
	zval_ptr_dtor(&iter->data);
}

static zend_result fh_iterator_valid(zend_object_iterator *iter) {
	fh_iterator *it = (fh_iterator *) iter;
	return it->pos < it->count ? SUCCESS : FAILURE;
}

static zval *fh_iterator_value(zend_object_iterator *iter) {
	fh_iterator *it = (fh_iterator *) iter;
	if (Z_ISUNDEF(it->value)) {
		zval member, value;
		if (it->pos >= it->count) {
			return NULL;
		}
		/* Loading may run user code that moves this very iterator. */
		fh_value_dup(&member, &it->members[it->pos].value);
		fh_value_load(&value, &member);
		fh_value_free(&member);
		fh_iterator_drop_value(it);
		ZVAL_COPY_VALUE(&it->value, &value);
	}
	return &it->value;
}

static void fh_iterator_key(zend_object_iterator *iter, zval *key) {
	fh_iterator *it = (fh_iterator *) iter;
	if (it->pos >= it->count) {
		ZVAL_NULL(key);
		return;
	}
	fh_member *m = &it->members[it->pos];
	if (!m->key) {
		ZVAL_LONG(key, m->h);
	} else if (ZSTR_LEN(m->key) && ZSTR_VAL(m->key)[0] == '\0') {
		const char *class_name, *prop_name;
		size_t len;
		zend_unmangle_property_name_ex(m->key, &class_name, &prop_name, &len);
		ZVAL_STRINGL(key, prop_name, len);
	} else {
		ZVAL_STR(key, fh_string_load(m->key));
	}
}

static void fh_iterator_forward(zend_object_iterator *iter) {
	fh_iterator *it = (fh_iterator *) iter;
	if (it->pos < it->count) {
		it->pos++;
	}
	fh_iterator_drop_value(it);
}

static void fh_iterator_rewind(zend_object_iterator *iter) {
	fh_iterator *it = (fh_iterator *) iter;
	fh_iterator_clear(it);
	it->members = fh_store_collect(fh_from_obj(Z_OBJ(iter->data))->shared, &it->count);
}

static HashTable *fh_iterator_gc(zend_object_iterator *iter, zval **table, int *n) {
	*table = &((fh_iterator *) iter)->value;
	*n = 1;
	return NULL;
}

static const zend_object_iterator_funcs fh_iterator_funcs = {
	.dtor = fh_iterator_dtor,
	.valid = fh_iterator_valid,
	.get_current_data = fh_iterator_value,
	.get_current_key = fh_iterator_key,
	.move_forward = fh_iterator_forward,
	.rewind = fh_iterator_rewind,
	.get_gc = fh_iterator_gc,
};

zend_object_iterator *fh_get_iterator(zend_class_entry *ce, zval *object, int by_ref) {
	if (by_ref) {
		zend_throw_error(NULL, "An iterator cannot be used with foreach by reference");
		return NULL;
	}
	fh_iterator *it = ecalloc(1, sizeof(*it));
	zend_iterator_init(&it->it);
	it->it.funcs = &fh_iterator_funcs;
	ZVAL_OBJ_COPY(&it->it.data, Z_OBJ_P(object));
	ZVAL_UNDEF(&it->value);
	return &it->it;
}
/* }}} */

/* {{{ property handlers */
#define FH_IN_GET   (1u << 0)
#define FH_IN_SET   (1u << 1)
#define FH_IN_UNSET (1u << 2)
#define FH_IN_ISSET (1u << 3)

/* The VM and the JIT compare cache_slot[0] with the class to take a shortcut
 * into the property table. We never let that match: the tag keeps our entries
 * apart while still using the slot. Layout: ce|1, fh_hints, property info. The
 * engine reads the last one after a fetch for writing without looking at the
 * class, so it always has to be what the engine would store there. The name of a
 * slot never changes, hence only declared members need another key. */
#define FH_SLOT_TAG(ce) ((void *) ((uintptr_t) (ce) | 1))

static zend_always_inline bool fh_slot_key(zend_object *obj, zend_string *name, void **cache_slot, fh_key *key) {
	if (UNEXPECTED(!cache_slot) || UNEXPECTED(CACHED_PTR_EX(cache_slot) != FH_SLOT_TAG(obj->ce))) {
		return false;
	}
	key->info = CACHED_PTR_EX(cache_slot + 2);
	key->str = key->info ? key->info->name : name;
	key->h = 0;
	key->hints = (fh_hints *) (cache_slot + 1);
	return true;
}

static zend_never_inline bool fh_find_prop_key(zend_object *obj, zend_string *name, bool silent, void **cache_slot, fh_key *key) {
	key->hints = NULL;
	key->str = name;
	key->h = 0;
	key->info = NULL;
	if (zend_hash_num_elements(&obj->ce->properties_info) || (ZSTR_LEN(name) && ZSTR_VAL(name)[0] == '\0')) {
		zend_property_info *info = zend_get_property_info(obj->ce, name, silent);
		if (UNEXPECTED(info == ZEND_WRONG_PROPERTY_INFO)) {
			return false;
		}
		if (info && !(info->flags & ZEND_ACC_STATIC)) {
			key->info = info;
			key->str = info->name;
		}
	}
	if (!key->info && ZEND_HANDLE_NUMERIC(name, key->h)) {
		key->str = NULL;
		return true;
	}
	if (cache_slot) {
		CACHE_PTR_EX(cache_slot, FH_SLOT_TAG(obj->ce));
		CACHE_PTR_EX(cache_slot + 2, (void *) key->info);
		key->hints = (fh_hints *) (cache_slot + 1);
		*key->hints = (fh_hints) {0, 0};
	}
	return true;
}

static zend_always_inline bool fh_prop_key(zend_object *obj, zend_string *name, bool silent, void **cache_slot, fh_key *key) {
	return EXPECTED(fh_slot_key(obj, name, cache_slot, key)) || fh_find_prop_key(obj, name, silent, cache_slot, key);
}

static uint32_t *fh_guard(zend_object *obj, zend_string *name) {
	return zend_get_property_guard(obj, name);
}

/* True if a hook has to run, false inside the property's own hook. */
static bool fh_hook_applies(const zend_property_info *info, zend_object *obj) {
	const zend_execute_data *ex = EG(current_execute_data);
	if (!ex || !ex->func || !ex->func->common.prop_info) {
		return true;
	}
	return ex->func->common.prop_info->prototype != info->prototype || Z_OBJ(ex->This) != obj;
}

static zend_always_inline bool fh_is_write_fetch(int type) {
	return type == BP_VAR_W || type == BP_VAR_RW || type == BP_VAR_UNSET;
}

/* Members other than objects are copies, so modifying them in place is lost. */
static void fh_indirect_modification(zend_object *obj, zend_string *name, zval *rv) {
	if (Z_TYPE_P(rv) != IS_OBJECT && !EG(exception)) {
		zend_error(E_NOTICE, "Indirect modification of overloaded property %s::$%s has no effect",
			ZSTR_VAL(obj->ce->name), ZSTR_VAL(name));
	}
}

/* The VM holds no reference on an object while it reads or writes a member, but
 * loading and saving values may run user code that drops the last one. */
static zend_always_inline void fh_unpin(zend_object *obj) {
	if (UNEXPECTED(GC_DELREF(obj) == 0)) {
		zend_objects_store_del(obj);
	}
}

static zend_always_inline zval *fh_read_member(zend_object *obj, zend_string *name, int type, void **cache_slot, zval *rv) {
	zend_class_entry *ce = obj->ce;
	fh_key key;
	bool accessible = fh_prop_key(obj, name, type == BP_VAR_IS || ce->__get, cache_slot, &key);

	if (EXPECTED(accessible)) {
		if (UNEXPECTED(key.info && key.info->hooks)) {
			zend_function *get = key.info->hooks[ZEND_PROPERTY_HOOK_GET];
			if (get && fh_hook_applies(key.info, obj)) {
				ZVAL_UNDEF(rv);
				GC_ADDREF(obj);
				zend_call_known_instance_method_with_0_params(get, obj, rv);
				OBJ_RELEASE(obj);
				if (Z_ISUNDEF_P(rv)) {
					return &EG(uninitialized_zval);
				}
				if (fh_is_write_fetch(type) && Z_TYPE_P(rv) != IS_OBJECT && !Z_ISREF_P(rv)) {
					zend_throw_error(NULL, "Indirect modification of %s::$%s is not allowed",
						ZSTR_VAL(ce->name), ZSTR_VAL(name));
				}
				return rv;
			}
			if (key.info->flags & ZEND_ACC_VIRTUAL) {
				zend_throw_error(NULL, get ? "Must not read from virtual property %s::$%s"
					: "Cannot read from set-only virtual property %s::$%s",
					ZSTR_VAL(ce->name), ZSTR_VAL(name));
				return &EG(uninitialized_zval);
			}
		}

		if (EXPECTED(fh_store_read(fh_from_obj(obj), &key, rv))) {
			if (UNEXPECTED(fh_is_write_fetch(type))) {
				if (key.info && (key.info->flags & ZEND_ACC_READONLY) && Z_TYPE_P(rv) != IS_OBJECT) {
					zend_readonly_property_indirect_modification_error(key.info);
				} else {
					fh_indirect_modification(obj, name, rv);
				}
			}
			return rv;
		}
		if (key.info && ZEND_TYPE_IS_SET(key.info->type)) {
			if (type != BP_VAR_IS) {
				zend_throw_error(NULL, "Typed property %s::$%s must not be accessed before initialization",
					ZSTR_VAL(key.info->ce->name), ZSTR_VAL(name));
			}
			return &EG(uninitialized_zval);
		}
	}

	if (type == BP_VAR_IS && ce->__isset) {
		uint32_t *guard = fh_guard(obj, name);
		if (!(*guard & FH_IN_ISSET)) {
			zval member, result;
			ZVAL_STR(&member, name);
			ZVAL_UNDEF(&result);
			GC_ADDREF(obj);
			*guard |= FH_IN_ISSET;
			zend_call_known_instance_method_with_1_params(ce->__isset, obj, &result, &member);
			*guard &= ~FH_IN_ISSET;
			bool isset = zend_is_true(&result);
			zval_ptr_dtor(&result);
			OBJ_RELEASE(obj);
			if (!isset) {
				return &EG(uninitialized_zval);
			}
		}
	}
	if (ce->__get) {
		uint32_t *guard = fh_guard(obj, name);
		if (!(*guard & FH_IN_GET)) {
			zval member;
			ZVAL_STR(&member, name);
			ZVAL_UNDEF(rv);
			GC_ADDREF(obj);
			*guard |= FH_IN_GET;
			zend_call_known_instance_method_with_1_params(ce->__get, obj, rv, &member);
			*guard &= ~FH_IN_GET;
			OBJ_RELEASE(obj);
			if (Z_ISUNDEF_P(rv)) {
				return &EG(uninitialized_zval);
			}
			if (fh_is_write_fetch(type) && !Z_ISREF_P(rv)) {
				fh_indirect_modification(obj, name, rv);
			}
			return rv;
		}
	}

	if (!accessible) {
		if (type != BP_VAR_IS) {
			zend_get_property_info(ce, name, 0); /* throws */
		}
		return &EG(uninitialized_zval);
	}
	if (fh_is_write_fetch(type)) {
		ZVAL_NULL(rv);
		fh_indirect_modification(obj, name, rv);
		return rv;
	}
	if (type != BP_VAR_IS) {
		zend_error(E_WARNING, "Undefined property: %s::$%s", ZSTR_VAL(ce->name), ZSTR_VAL(name));
	}
	return &EG(uninitialized_zval);
}

/* A trace of the JIT made for a number adds a reference to any other value it gets,
 * even if that was returned in rv and is its own already, and leaks it (PHP 8.6.1,
 * zend_jit_fetch_obj_r_slow_ex() with a ZREG_ZVAL_COPY exit; the same happens to
 * __get() of ordinary classes). Members that change their type in another thread
 * would do that all the time, so return a value the caller has to copy. Objects and
 * arrays with objects are left alone, as this delays the release until the next
 * read. */
static zend_never_inline zval *fh_lend(zval *rv) {
	zval old;

	if (Z_TYPE_P(rv) != IS_STRING && (Z_TYPE_P(rv) != IS_ARRAY || !fh_array_is_data(Z_ARRVAL_P(rv)))) {
		return rv;
	}
	while (!Z_ISUNDEF(FHG(lent))) { /* a destructor may read members, too */
		ZVAL_COPY_VALUE(&old, &FHG(lent));
		ZVAL_UNDEF(&FHG(lent));
		zval_ptr_dtor(&old);
	}
	ZVAL_COPY_VALUE(&FHG(lent), rv);
	ZVAL_UNDEF(rv);
	return &FHG(lent);
}

static zend_never_inline zval *fh_read_property_slow(zend_object *obj, zend_string *name, int type, void **cache_slot, zval *rv) {
	GC_ADDREF(obj);
	zval *result = fh_read_member(obj, name, type, cache_slot, rv);
	fh_unpin(obj);
	if (UNEXPECTED(EG(exception)) && result == rv && !fh_is_write_fetch(type)) {
		/* A destructor threw. Not every caller releases rv in this case. */
		zval_ptr_dtor(rv);
		return &EG(uninitialized_zval);
	}
	if (UNEXPECTED(FHG(lend)) && result == rv && Z_REFCOUNTED_P(rv) && !fh_is_write_fetch(type)) {
		return fh_lend(rv);
	}
	return result;
}

/* The common case: the object has not changed since the last read. No user code can
 * run and nothing is thrown, so neither obj has to be pinned nor thread local data
 * is needed. */
static zval *fh_read_property(zend_object *obj, zend_string *name, int type, void **cache_slot, zval *rv) {
	fh_object *o = fh_from_obj(obj);
	fh_key key;

	if (EXPECTED(type == BP_VAR_R || type == BP_VAR_IS) && EXPECTED(fh_slot_key(obj, name, cache_slot, &key))
	 && EXPECTED(!key.info || !key.info->hooks) && EXPECTED(fh_cache_is_valid(o))) {
		/* Only the hint: without any call there is no stack frame either. */
		const HashTable *cache = o->cache;
		uint32_t i = key.hints->cache;
		if (EXPECTED(i < cache->nNumUsed) && EXPECTED(!HT_IS_PACKED(cache)) && EXPECTED(cache->arData[i].key == key.str)) {
			const zval *value = &cache->arData[i].val;
			if (EXPECTED(!Z_REFCOUNTED_P(value)) || !o->lend) {
				ZVAL_COPY(rv, value);
				return rv;
			}
		}
	}
	return fh_read_property_slow(obj, name, type, cache_slot, rv);
}

/* The value of an assignment is what was stored, and optimized code relies on it
 * having the member's type. Takes over stored. type is the one value had; value
 * itself may be gone if the engine does not need it, see fh_store_put(). */
static zval *fh_written(zval *value, uint8_t type, zval *stored) {
	const zend_execute_data *ex = EG(current_execute_data);
	if (Z_TYPE_P(stored) == type) {
		zval_ptr_dtor(stored);
		return value;
	}
	if (ex && ex->func && ZEND_USER_CODE(ex->func->type)) {
		const zend_op *opline = ex->opline;
		if (opline->opcode == ZEND_ASSIGN_OBJ_OP) {
			/* The engine ignores what we return and uses its own temporary. */
			zval_ptr_dtor(value);
			ZVAL_COPY(value, stored);
		} else if ((opline->opcode == ZEND_PRE_INC_OBJ || opline->opcode == ZEND_PRE_DEC_OBJ)
		 && opline->result_type != IS_UNUSED) {
			/* Here it has already copied that temporary. */
			zval *result = ZEND_CALL_VAR(ex, opline->result.var);
			zval_ptr_dtor(result);
			ZVAL_COPY(result, stored);
		}
	}
	return fh_keep(stored);
}

/* True if value can be stored in the member without any check or conversion. */
static zend_always_inline bool fh_accepts(const zend_property_info *info, const zval *value) {
	return !info || (!info->hooks && !(info->flags & (ZEND_ACC_READONLY | ZEND_ACC_PPP_SET_MASK))
		&& (!ZEND_TYPE_IS_SET(info->type) || ZEND_TYPE_CONTAINS_CODE(info->type, Z_TYPE_P(value))));
}

static zend_always_inline zval *fh_write_member(zend_object *obj, zend_string *name, zval *value, void **cache_slot) {
	zend_class_entry *ce = obj->ce;
	fh_object *o = fh_from_obj(obj);
	fh_key key;
	bool accessible = fh_prop_key(obj, name, ce->__set != NULL, cache_slot, &key);

	if (UNEXPECTED(ce->__set) && !(accessible && key.info && key.info->hooks)) {
		/* __set() is only for members that do not exist or are out of reach. */
		bool exists = false;
		if (accessible) {
			fh_store_lock(o->shared);
			exists = fh_find_in_store(o->shared, &key) != NULL;
			fh_store_unlock(o->shared);
		}
		if (!exists && !(accessible && key.info && ZEND_TYPE_IS_SET(key.info->type))) {
			uint32_t *guard = fh_guard(obj, name);
			if (!(*guard & FH_IN_SET)) {
				zval member;
				ZVAL_STR(&member, name);
				GC_ADDREF(obj);
				*guard |= FH_IN_SET;
				zend_call_known_instance_method_with_2_params(ce->__set, obj, NULL, &member, value);
				*guard &= ~FH_IN_SET;
				OBJ_RELEASE(obj);
				return EG(exception) ? &EG(error_zval) : value;
			}
			if (!accessible) {
				zend_get_property_info(ce, name, 0); /* throws */
				return &EG(error_zval);
			}
		}
	}
	if (UNEXPECTED(!accessible)) {
		return &EG(error_zval);
	}

	const zend_property_info *info = key.info;
	zval *kept = NULL;
	if (EXPECTED(fh_accepts(info, value))) {
		if (Z_TYPE_P(value) > IS_STRING) {
			key.hints = NULL; /* see below */
		}
		fh_store_write_kept(o, &key, value, false, &kept);
		return EG(exception) ? &EG(error_zval) : kept ? kept : value;
	}
	/* The conversion of the value may run user code, which may get to the same opcode
	 * with an ordinary object. Then the cache slot belongs to the engine again. */
	key.hints = NULL;

	if (info->hooks) {
		zend_function *set = info->hooks[ZEND_PROPERTY_HOOK_SET];
		if (set && fh_hook_applies(info, obj)) {
			if ((info->flags & ZEND_ACC_PPP_SET_MASK) && !zend_asymmetric_property_has_set_access(info)) {
				zend_asymmetric_visibility_property_modification_error(info, "modify");
				return &EG(error_zval);
			}
			GC_ADDREF(obj);
			zend_call_known_instance_method_with_1_params(set, obj, NULL, value);
			OBJ_RELEASE(obj);
			return EG(exception) ? &EG(error_zval) : value;
		}
		if (info->flags & ZEND_ACC_VIRTUAL) {
			zend_throw_error(NULL, set ? "Must not write to virtual property %s::$%s"
				: "Property %s::$%s is read-only", ZSTR_VAL(ce->name), ZSTR_VAL(name));
			return &EG(error_zval);
		}
	}

	if ((info->flags & ZEND_ACC_PPP_SET_MASK) && !zend_asymmetric_property_has_set_access(info)) {
		if (info->flags & ZEND_ACC_READONLY) {
			bool exists;
			fh_store_lock(o->shared);
			exists = fh_find_in_store(o->shared, &key) != NULL;
			fh_store_unlock(o->shared);
			if (exists) {
				zend_readonly_property_modification_error(info);
				return &EG(error_zval);
			}
		}
		zend_asymmetric_visibility_property_modification_error(info, "modify");
		return &EG(error_zval);
	}

	zval tmp;
	uint8_t type = Z_TYPE_P(value);
	ZVAL_COPY_DEREF(&tmp, value);
	if (ZEND_TYPE_IS_SET(info->type)) {
		if (!zend_verify_property_type(info, &tmp, fh_strict_types())) {
			zval_ptr_dtor(&tmp);
			return &EG(error_zval);
		}
	}
	if (!fh_store_write_kept(o, &key, &tmp, (info->flags & ZEND_ACC_READONLY) != 0, &kept)) {
		zend_readonly_property_modification_error(info);
	}
	if (EG(exception)) {
		zval_ptr_dtor(&tmp);
		return &EG(error_zval);
	}
	if (kept) {
		zval_ptr_dtor(&tmp);
		return kept;
	}
	return fh_written(value, type, &tmp);
}

static zend_never_inline zval *fh_write_property_slow(zend_object *obj, zend_string *name, zval *value, void **cache_slot) {
	GC_ADDREF(obj);
	zval *result = fh_write_member(obj, name, value, cache_slot);
	fh_unpin(obj);
	return result;
}

/* The common case: a scalar or string for a member that accepts it as it is. Nothing
 * touches obj after user code may have run, see fh_store_put(). */
static zval *fh_write_property(zend_object *obj, zend_string *name, zval *value, void **cache_slot) {
	fh_key key;

	if (EXPECTED(fh_slot_key(obj, name, cache_slot, &key)) && EXPECTED(Z_TYPE_P(value) <= IS_STRING)
	 && EXPECTED(fh_accepts(key.info, value)) && EXPECTED(!obj->ce->__set)) {
		zval stored;
		if (Z_TYPE_P(value) != IS_STRING) {
			ZVAL_COPY_VALUE(&stored, value);
		} else {
			fh_value_save(&stored, value, false);
		}
		zval *kept = NULL;
		fh_store_put(fh_from_obj(obj), &key, value, &stored, false, &kept);
		return UNEXPECTED(kept) ? kept : value;
	}
	return fh_write_property_slow(obj, name, value, cache_slot);
}

static ZEND_COLD void fh_readonly_unset_error(const zend_property_info *info) {
	zend_throw_error(NULL, "Cannot unset readonly property %s::$%s",
		ZSTR_VAL(info->ce->name), zend_get_unmangled_property_name(info->name));
}

static bool fh_store_has(fh_object *o, const fh_key *key, int check, bool *exists) {
	zval *slot = fh_cache_find(o, key);
	bool result;

	if (slot) {
		*exists = true;
		return check == ZEND_PROPERTY_EXISTS
			|| (check == ZEND_PROPERTY_NOT_EMPTY ? zend_is_true(slot) : Z_TYPE_P(slot) != IS_NULL);
	}
	fh_store_lock(o->shared);
	slot = fh_find_in_store(o->shared, key);
	*exists = slot != NULL;
	result = slot && (check == ZEND_PROPERTY_EXISTS
		|| (check == ZEND_PROPERTY_NOT_EMPTY ? fh_value_is_true(slot) : Z_TYPE_P(slot) != IS_NULL));
	fh_store_unlock(o->shared);
	return result;
}

static int fh_has_property(zend_object *obj, zend_string *name, int check, void **cache_slot) {
	zend_class_entry *ce = obj->ce;
	fh_key key;
	bool exists = false;

	if (EXPECTED(fh_prop_key(obj, name, true, cache_slot, &key))) {
		if (UNEXPECTED(key.info && key.info->hooks)) {
			zend_function *get = key.info->hooks[ZEND_PROPERTY_HOOK_GET];
			if (check == ZEND_PROPERTY_EXISTS) {
				return 1;
			}
			if (get && fh_hook_applies(key.info, obj)) {
				zval rv;
				ZVAL_UNDEF(&rv);
				GC_ADDREF(obj);
				zend_call_known_instance_method_with_0_params(get, obj, &rv);
				OBJ_RELEASE(obj);
				bool result = check == ZEND_PROPERTY_NOT_EMPTY ? zend_is_true(&rv)
					: Z_TYPE(rv) != IS_UNDEF && Z_TYPE(rv) != IS_NULL;
				zval_ptr_dtor(&rv);
				return result;
			}
			if (key.info->flags & ZEND_ACC_VIRTUAL) {
				return 0;
			}
		}
		bool result = fh_store_has(fh_from_obj(obj), &key, check, &exists);
		if (exists || (key.info && ZEND_TYPE_IS_SET(key.info->type))) {
			return result;
		}
	}

	if (check != ZEND_PROPERTY_EXISTS && ce->__isset) {
		uint32_t *guard = fh_guard(obj, name);
		if (!(*guard & FH_IN_ISSET)) {
			zval member, rv;
			ZVAL_STR(&member, name);
			ZVAL_UNDEF(&rv);
			GC_ADDREF(obj);
			*guard |= FH_IN_ISSET;
			zend_call_known_instance_method_with_1_params(ce->__isset, obj, &rv, &member);
			*guard &= ~FH_IN_ISSET;
			bool result = zend_is_true(&rv);
			zval_ptr_dtor(&rv);
			if (check == ZEND_PROPERTY_NOT_EMPTY && result) {
				result = false;
				if (EXPECTED(!EG(exception)) && ce->__get && !(*guard & FH_IN_GET)) {
					ZVAL_UNDEF(&rv);
					*guard |= FH_IN_GET;
					zend_call_known_instance_method_with_1_params(ce->__get, obj, &rv, &member);
					*guard &= ~FH_IN_GET;
					result = zend_is_true(&rv);
					zval_ptr_dtor(&rv);
				}
			}
			OBJ_RELEASE(obj);
			return result;
		}
	}
	return 0;
}

static void fh_unset_property(zend_object *obj, zend_string *name, void **cache_slot) {
	zend_class_entry *ce = obj->ce;
	fh_key key;
	bool accessible = fh_prop_key(obj, name, ce->__unset != NULL, cache_slot, &key);

	if (accessible) {
		if (key.info && key.info->hooks) {
			zend_throw_error(NULL, "Cannot unset hooked property %s::$%s", ZSTR_VAL(ce->name), ZSTR_VAL(name));
			return;
		}
		if (key.info && (key.info->flags & (ZEND_ACC_READONLY | ZEND_ACC_PPP_SET_MASK))) {
			if (key.info->flags & ZEND_ACC_READONLY) {
				fh_readonly_unset_error(key.info);
				return;
			}
			if (!zend_asymmetric_property_has_set_access(key.info)) {
				zend_asymmetric_visibility_property_modification_error(key.info, "unset");
				return;
			}
		}
		if (fh_store_delete(fh_from_obj(obj), &key)) {
			return;
		}
	}
	if (ce->__unset) {
		uint32_t *guard = fh_guard(obj, name);
		if (!(*guard & FH_IN_UNSET)) {
			zval member;
			ZVAL_STR(&member, name);
			GC_ADDREF(obj);
			*guard |= FH_IN_UNSET;
			zend_call_known_instance_method_with_1_params(ce->__unset, obj, NULL, &member);
			*guard &= ~FH_IN_UNSET;
			OBJ_RELEASE(obj);
		} else if (!accessible) {
			zend_get_property_info(ce, name, 0); /* throws */
		}
	}
}

/* Without a pointer the engine falls back to read_property/write_property. */
static zval *fh_get_property_ptr_ptr(zend_object *obj, zend_string *name, int type, void **cache_slot) {
	return NULL;
}
/* }}} */

/* {{{ dimension handlers */

/* $t['name'] and $t->name are the same member, whatever the visibility. */
static void fh_dim_key(zend_class_entry *ce, zend_string *str, fh_key *key) {
	key->str = str;
	key->h = 0;
	key->info = NULL;
	key->hints = NULL;
	if (zend_hash_num_elements(&ce->properties_info)) {
		zend_property_info *info = zend_hash_find_ptr(&ce->properties_info, str);
		if (info && !(info->flags & ZEND_ACC_STATIC)) {
			key->str = info->name;
			key->info = info;
			return;
		}
	}
	if (ZEND_HANDLE_NUMERIC(str, key->h)) {
		key->str = NULL;
	}
}

static zend_always_inline bool fh_offset_key(zend_object *obj, zval *offset, fh_key *key) {
	ZVAL_DEREF(offset);
	switch (Z_TYPE_P(offset)) {
		case IS_LONG:
			key->h = Z_LVAL_P(offset);
			break;
		case IS_STRING:
			fh_dim_key(obj->ce, Z_STR_P(offset), key);
			return true;
		case IS_NULL:
			fh_dim_key(obj->ce, ZSTR_EMPTY_ALLOC(), key);
			return true;
		case IS_FALSE:
		case IS_TRUE:
			key->h = Z_TYPE_P(offset) == IS_TRUE;
			break;
		case IS_DOUBLE:
			key->h = zend_dval_to_lval_safe(Z_DVAL_P(offset));
			break;
		case IS_RESOURCE:
			key->h = Z_RES_HANDLE_P(offset);
			break;
		default:
			zend_type_error("Cannot access offset of type %s on %s", zend_zval_type_name(offset), ZSTR_VAL(obj->ce->name));
			return false;
	}
	key->str = NULL;
	key->info = NULL;
	key->hints = NULL;
	return true;
}

static zval *fh_read_dimension(zend_object *obj, zval *offset, int type, zval *rv) {
	fh_object *o = fh_from_obj(obj);
	fh_key key;

	if (UNEXPECTED(o->shared->cls->flags & (FH_CLS_OFFSET_GET | FH_CLS_OFFSET_HAS))) {
		return zend_std_read_dimension(obj, offset, type, rv);
	}
	if (UNEXPECTED(!offset)) {
		zend_throw_error(NULL, "Cannot use [] for reading");
		return NULL;
	}
	if (!fh_offset_key(obj, offset, &key)) {
		return NULL;
	}
	GC_ADDREF(obj);
	if (!fh_store_read(o, &key, rv)) {
		ZVAL_NULL(rv);
	}
	fh_unpin(obj);
	return rv; /* the engine itself complains about indirect modifications */
}

/* Declared members keep their type and readonly guarantees via offsets, too. */
static void fh_write_offset(zend_object *obj, const fh_key *key, zval *value) {
	fh_object *o = fh_from_obj(obj);
	const zend_property_info *info = key ? key->info : NULL;

	if (EXPECTED(!info || (!ZEND_TYPE_IS_SET(info->type) && !(info->flags & ZEND_ACC_READONLY)))) {
		fh_store_write(o, key, value, false);
		return;
	}
	zval tmp;
	ZVAL_COPY_DEREF(&tmp, value);
	if (!ZEND_TYPE_IS_SET(info->type) || zend_verify_property_type(info, &tmp, fh_strict_types())) {
		if (!fh_store_write(o, key, &tmp, (info->flags & ZEND_ACC_READONLY) != 0)) {
			zend_readonly_property_modification_error(info);
		}
	}
	zval_ptr_dtor(&tmp);
}

static void fh_write_dimension(zend_object *obj, zval *offset, zval *value) {
	fh_key key;

	if (UNEXPECTED(fh_from_obj(obj)->shared->cls->flags & FH_CLS_OFFSET_SET)) {
		zend_std_write_dimension(obj, offset, value);
		return;
	}
	GC_ADDREF(obj);
	if (offset) {
		ZVAL_DEREF(offset);
	}
	if (!offset || Z_TYPE_P(offset) == IS_NULL) {
		fh_write_offset(obj, NULL, value);
	} else if (fh_offset_key(obj, offset, &key)) {
		fh_write_offset(obj, &key, value);
	}
	fh_unpin(obj);
}

static int fh_has_dimension(zend_object *obj, zval *offset, int check_empty) {
	fh_object *o = fh_from_obj(obj);
	fh_key key;
	bool exists;

	if (UNEXPECTED(o->shared->cls->flags & (FH_CLS_OFFSET_HAS | FH_CLS_OFFSET_GET))) {
		return zend_std_has_dimension(obj, offset, check_empty);
	}
	return fh_offset_key(obj, offset, &key)
		&& fh_store_has(o, &key, check_empty ? ZEND_PROPERTY_NOT_EMPTY : ZEND_PROPERTY_ISSET, &exists);
}

static void fh_unset_dimension(zend_object *obj, zval *offset) {
	if (UNEXPECTED(fh_from_obj(obj)->shared->cls->flags & FH_CLS_OFFSET_UNSET)) {
		zend_std_unset_dimension(obj, offset);
	} else {
		fh_offset_unset(obj, offset);
	}
}

/* ArrayAccess methods: reached by explicit calls and from overriding classes,
 * hence never dispatch back to an override. */
bool fh_offset_get(zend_object *obj, zval *offset, zval *rv) {
	fh_key key;
	if (!fh_offset_key(obj, offset, &key) || !fh_store_read(fh_from_obj(obj), &key, rv)) {
		ZVAL_NULL(rv);
		return false;
	}
	return true;
}

void fh_offset_set(zend_object *obj, zval *offset, zval *value) {
	fh_key key;
	if (Z_TYPE_P(offset) == IS_NULL) {
		fh_write_offset(obj, NULL, value);
	} else if (fh_offset_key(obj, offset, &key)) {
		fh_write_offset(obj, &key, value);
	}
}

bool fh_offset_exists(zend_object *obj, zval *offset) {
	fh_key key;
	bool exists;
	return fh_offset_key(obj, offset, &key) && fh_store_has(fh_from_obj(obj), &key, ZEND_PROPERTY_ISSET, &exists);
}

void fh_offset_unset(zend_object *obj, zval *offset) {
	fh_key key;
	if (fh_offset_key(obj, offset, &key)) {
		if (key.info && (key.info->flags & ZEND_ACC_READONLY)) {
			fh_readonly_unset_error(key.info);
		} else {
			fh_store_delete(fh_from_obj(obj), &key);
		}
	}
}
/* }}} */

/* {{{ whole object handlers */
static zend_result fh_count_elements(zend_object *obj, zend_long *count) {
	fh_shared *s = fh_from_obj(obj)->shared;
	if (s->cls->flags & FH_CLS_COUNT) {
		return FAILURE; /* lets count() call the method */
	}
	*count = fh_store_count(s);
	return SUCCESS;
}

static HashTable *fh_get_properties(zend_object *obj) {
	fh_object *o = fh_from_obj(obj);
	HashTable *old = obj->properties;
	/* array_walk() asks for the table before every step and must not lose its
	 * position. */
	if (o->shared->queue) {
		fh_store_count(o->shared); /* brings the version up to date */
	}
	uint64_t version = atomic_load_explicit(&o->shared->version, memory_order_acquire);
	if (old && o->table_version == version) {
		return old;
	}
	o->table_version = version;
	obj->properties = fh_store_to_array(o);
	if (old) {
		zend_array_release(old);
	}
	return obj->properties;
}

static zend_array *fh_get_properties_for(zend_object *obj, zend_prop_purpose purpose) {
	if (purpose == ZEND_PROP_PURPOSE_DEBUG && obj->ce->__debugInfo) {
		int is_temp;
		HashTable *ht = zend_std_get_debug_info(obj, &is_temp);
		if (ht && !is_temp) {
			GC_TRY_ADDREF(ht);
		}
		return ht;
	}
	HashTable *ht = fh_store_to_array(fh_from_obj(obj));
	if (obj->ce == fh_ce_atomic) {
		zval value;
		ZVAL_LONG(&value, atomic_load(&fh_from_obj(obj)->shared->integer));
		zend_hash_str_add_new(ht, ZEND_STRL("value"), &value);
	}
	return ht;
}

static HashTable *fh_get_gc(zend_object *obj, zval **table, int *n) {
	fh_object *o = fh_from_obj(obj);
	*table = NULL;
	*n = 0;
	if (!obj->properties) {
		return o->cache;
	}
	if (o->cache) {
		zval *v;
		zend_get_gc_buffer *buffer = zend_get_gc_buffer_create();
		ZEND_HASH_FOREACH_VAL(o->cache, v) {
			zend_get_gc_buffer_add_zval(buffer, v);
		} ZEND_HASH_FOREACH_END();
		zend_get_gc_buffer_use(buffer, table, n);
	}
	return obj->properties;
}

static int fh_compare(zval *a, zval *b) {
	ZEND_COMPARE_OBJECTS_FALLBACK(a, b);
	return fh_from_obj(Z_OBJ_P(a))->shared == fh_from_obj(Z_OBJ_P(b))->shared ? 0 : ZEND_UNCOMPARABLE;
}
/* }}} */

/* {{{ Queue and Atomic only change through their own methods */
void fh_sealed_error(zend_class_entry *ce) {
	zend_throw_error(NULL, "%s can only be changed with its own methods", ZSTR_VAL(ce->name));
}

static zval *fh_sealed_write_property(zend_object *obj, zend_string *name, zval *value, void **cache_slot) {
	fh_sealed_error(obj->ce);
	return &EG(error_zval);
}

static void fh_sealed_unset_property(zend_object *obj, zend_string *name, void **cache_slot) {
	fh_sealed_error(obj->ce);
}

static void fh_sealed_write_dimension(zend_object *obj, zval *offset, zval *value) {
	fh_sealed_error(obj->ce);
}

static void fh_sealed_unset_dimension(zend_object *obj, zval *offset) {
	fh_sealed_error(obj->ce);
}
/* }}} */

/* {{{ lifecycle */
void fh_object_minit(void) {
	for (int i = 0; i < FH_LOTS; i++) {
		pthread_mutex_init(&fh_lots[i].mutex, NULL);
		pthread_cond_init(&fh_lots[i].cond, NULL);
	}
	zend_observer_error_register(fh_error_raised);
	memcpy(&fh_handlers, zend_get_std_object_handlers(), sizeof(fh_handlers));
	fh_handlers.offset = offsetof(fh_object, std);
	fh_handlers.dtor_obj = fh_dtor_obj;
	fh_handlers.free_obj = fh_free_obj;
	fh_handlers.clone_obj = fh_clone_obj;
	fh_handlers.clone_obj_with = NULL;
	fh_handlers.read_property = fh_read_property;
	fh_handlers.write_property = fh_write_property;
	fh_handlers.has_property = fh_has_property;
	fh_handlers.unset_property = fh_unset_property;
	fh_handlers.get_property_ptr_ptr = fh_get_property_ptr_ptr;
	fh_handlers.read_dimension = fh_read_dimension;
	fh_handlers.write_dimension = fh_write_dimension;
	fh_handlers.has_dimension = fh_has_dimension;
	fh_handlers.unset_dimension = fh_unset_dimension;
	fh_handlers.count_elements = fh_count_elements;
	fh_handlers.get_properties = fh_get_properties;
	fh_handlers.get_properties_for = fh_get_properties_for;
	fh_handlers.get_gc = fh_get_gc;
	fh_handlers.compare = fh_compare;

	memcpy(&fh_sealed_handlers, &fh_handlers, sizeof(fh_handlers));
	fh_sealed_handlers.write_property = fh_sealed_write_property;
	fh_sealed_handlers.unset_property = fh_sealed_unset_property;
	fh_sealed_handlers.write_dimension = fh_sealed_write_dimension;
	fh_sealed_handlers.unset_dimension = fh_sealed_unset_dimension;
}

void fh_object_activate(void) {
	zend_hash_init(&FHG(handles), 64, NULL, NULL, 1);
	zend_hash_init(&FHG(class_info), 32, NULL, fh_class_info_dtor, 1);
	zend_hash_init(&FHG(class_local), 32, NULL, NULL, 1);
	FHG(class_local_max) = FH_CLASS_LOCAL_MIN;
	FHG(release_queue) = NULL;
	FHG(freeing) = NULL;
	FHG(releasing) = false;
	FHG(locked) = NULL;
	FHG(error_frame) = NULL;
	ZVAL_UNDEF(&FHG(written));
	ZVAL_UNDEF(&FHG(lent));
	fh_value_activate();
	/* "disable" is final, everything else can be changed at runtime. */
	zend_string *jit = zend_ini_str(ZEND_STRL("opcache.jit"), false);
	FHG(lend) = jit && !zend_string_equals_literal_ci(jit, "disable")
		&& zend_ini_long(ZEND_STRL("opcache.jit_buffer_size"), false) > 0;
}

/* Objects owned by this context alone die now, in an orderly fashion: first
 * their destructor, then what they contain. */
void fh_object_sweep(void) {
	bool progress;

	zval_ptr_dtor(&FHG(written));
	ZVAL_UNDEF(&FHG(written));
	FHG(lend) = false;
	zval_ptr_dtor(&FHG(lent));
	ZVAL_UNDEF(&FHG(lent));
again:
	do {
		progress = false;
		uint32_t count = zend_hash_num_elements(&FHG(handles)), n = 0;
		if (!count) {
			break;
		}
		zend_object **list = safe_emalloc(count, sizeof(*list), 0), *obj;
		ZEND_HASH_FOREACH_PTR(&FHG(handles), obj) {
			fh_shared *s = fh_from_obj(obj)->shared;
			if (atomic_load_explicit(&s->refs, memory_order_acquire) == 1
			 && (fh_store_count(s)
			  || ((s->cls->flags & FH_CLS_DESTRUCTOR) && !atomic_load_explicit(&s->destructed, memory_order_relaxed)))) {
				GC_ADDREF(obj);
				list[n++] = obj;
			}
		} ZEND_HASH_FOREACH_END();
		for (uint32_t i = 0; i < n; i++) {
			fh_shared *s = fh_from_obj(list[i])->shared;
			if ((s->cls->flags & FH_CLS_DESTRUCTOR) && !atomic_exchange_explicit(&s->destructed, true, memory_order_relaxed)) {
				progress = true;
				zend_objects_destroy_object(list[i]);
			}
		}
		for (uint32_t i = 0; i < n; i++) {
			fh_object *o = fh_from_obj(list[i]);
			if (atomic_load_explicit(&o->shared->refs, memory_order_acquire) == 1 && zend_hash_num_elements(&o->shared->props)) {
				zval members;
				progress = true;
				/* handles in the cache keep the members alive */
				fh_store_chunk(o, ZEND_LONG_MAX, true, &members);
				fh_cache_drop(o);
				zval_ptr_dtor(&members);
			}
			OBJ_RELEASE(list[i]);
		}
		efree(list);
	} while (progress && !EG(exception));

	/* What is left is referenced by others as well. They may drop their references
	 * when we can no longer run a destructor, so leave the last one to them. */
	zend_object *obj;
	bool last = false;
	ZEND_HASH_FOREACH_PTR(&FHG(handles), obj) {
		fh_object *o = fh_from_obj(obj);
		fh_shared *s = o->shared;
		if (!(s->cls->flags & FH_CLS_DESTRUCTOR) || atomic_load_explicit(&s->destructed, memory_order_relaxed)) {
			continue;
		}
		if (fh_handle_detach(o)) {
			/* s may be freed and its address reused from now on */
			o->unlisted = true;
			GC_ADD_FLAGS(obj, IS_OBJ_DESTRUCTOR_CALLED);
			zend_hash_index_del(&FHG(handles), fh_ptr_key(s));
		} else {
			last = true;
		}
	} ZEND_HASH_FOREACH_END();
	if (last && !EG(exception)) {
		goto again;
	}
}

void fh_object_deactivate(void) {
	zend_ulong key;

	fh_value_deactivate();
	/* Left behind by a fatal error in a destructor. */
	fh_release_queued();
	ZEND_HASH_FOREACH_NUM_KEY(&FHG(class_local), key) {
		fh_class_local_release(FH_CLASS_LOCAL(key));
	} ZEND_HASH_FOREACH_END();
	zend_hash_destroy(&FHG(class_local));
	zend_hash_destroy(&FHG(class_info));
	zend_hash_destroy(&FHG(handles));
}

void fh_object_fork_child(void) {
	/* The threads that used them are gone, and they protect no data. */
	for (int i = 0; i < FH_LOTS; i++) {
		pthread_mutex_init(&fh_lots[i].mutex, NULL);
		pthread_cond_init(&fh_lots[i].cond, NULL);
	}
}

void fh_object_mshutdown(void) {
	for (int i = 0; i < FH_LOTS; i++) {
		pthread_mutex_destroy(&fh_lots[i].mutex);
		pthread_cond_destroy(&fh_lots[i].cond);
	}
}
/* }}} */
