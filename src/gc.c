/*
 * Cycle collector for shared objects.
 *
 * Reference counts of shared objects only count strong references: handles,
 * slots, tasks of a worker and running threads. An object is garbage if all of its references come
 * from slots of objects that are garbage themselves. The collector first guesses
 * such a set while other threads keep running. It then locks the stores and queues
 * of the whole set and counts again: with the locks held nobody can follow a slot,
 * so nobody can get hold of an object any more that is only referenced from there.
 */
#include "../php_fhreads.h"

static pthread_mutex_t fh_gc_lock = PTHREAD_MUTEX_INITIALIZER;     /* one collector */
/* The candidates. Every object has its place in one of several lists, so that threads
 * which drop many objects do not all queue for the same lock. */
#define FH_BUFFERS 16
static struct fh_buffer {
	_Alignas(128) fh_lock lock;
	fh_shared *first;
	_Atomic uint32_t count; /* only written with the lock */
} fh_buffers[FH_BUFFERS];
static _Atomic uint32_t fh_threshold = 10000; /* of all lists, changed by the collector */
/* Threads that vanished in a fork() may have left stores locked. */
static bool fh_gc_disabled;

static zend_always_inline struct fh_buffer *fh_buffer_of(const fh_shared *s) {
	return &fh_buffers[((uint64_t) (uintptr_t) s * UINT64_C(0x9E3779B97F4A7C15)) >> 60];
}

/* The list is locked. */
static void fh_buffer_unlink(struct fh_buffer *b, fh_shared *s) {
	if (s->gc_prev) {
		s->gc_prev->gc_next = s->gc_next;
	} else {
		b->first = s->gc_next;
	}
	if (s->gc_next) {
		s->gc_next->gc_prev = s->gc_prev;
	}
	s->gc_next = s->gc_prev = NULL;
	atomic_store_explicit(&b->count, atomic_load_explicit(&b->count, memory_order_relaxed) - 1, memory_order_relaxed);
	atomic_store_explicit(&s->gc_state, 0, memory_order_release);
}

/* The list is locked. */
static void fh_buffer_link(struct fh_buffer *b, fh_shared *s) {
	if (!fh_gc_is_buffered(s)) {
		s->gc_prev = NULL;
		s->gc_next = b->first;
		if (b->first) {
			b->first->gc_prev = s;
		}
		b->first = s;
		atomic_store_explicit(&b->count, atomic_load_explicit(&b->count, memory_order_relaxed) + 1, memory_order_relaxed);
		atomic_store_explicit(&s->gc_state, 1, memory_order_release);
	}
}

static void fh_buffer_add(fh_shared *s) {
	struct fh_buffer *b = fh_buffer_of(s);
	fh_lock_acquire(&b->lock);
	fh_buffer_link(b, s);
	fh_lock_release(&b->lock);
}

/* Both have to happen in one step for the collector, which empties the lists with
 * the same locks. If it ran after the object was listed and before the reference is
 * gone, it would find the object in use and forget about it for good. Afterwards is
 * too late to list it, as others may have freed it by then. */
bool fh_gc_leave(fh_shared *s) {
	struct fh_buffer *b = fh_buffer_of(s);
	bool left = false;
	fh_lock_acquire(&b->lock);
	uint32_t refs = atomic_load_explicit(&s->refs, memory_order_relaxed);
	if (refs > 1) {
		fh_buffer_link(b, s);
		do {
			left = atomic_compare_exchange_weak_explicit(&s->refs, &refs, refs - 1, memory_order_acq_rel, memory_order_relaxed);
		} while (!left && refs > 1);
	}
	fh_lock_release(&b->lock);
	return left;
}

void fh_gc_maybe_run(const fh_shared *s) {
	if (atomic_load_explicit(&fh_buffer_of(s)->count, memory_order_relaxed)
	  >= atomic_load_explicit(&fh_threshold, memory_order_relaxed) / FH_BUFFERS && FHG(active)) {
		fh_gc_run(FH_GC_AUTO);
	}
}

void fh_gc_fork(fh_fork_phase phase, bool threads_lost) {
	for (int i = 0; i < FH_BUFFERS; i++) {
		if (phase == FH_FORK_PREPARE) {
			fh_lock_acquire(&fh_buffers[i].lock);
			continue;
		}
#if defined(__APPLE__) && !defined(FH_TSAN)
		if (phase == FH_FORK_CHILD) {
			/* It knows its owner, and in the child the same thread is another one. */
			fh_lock_init(&fh_buffers[i].lock);
			continue;
		}
#endif
		fh_lock_release(&fh_buffers[i].lock);
	}
	if (phase != FH_FORK_PREPARE) {
		fh_gc_disabled |= threads_lost;
	}
}

void fh_gc_forget(fh_shared *s) {
	struct fh_buffer *b = fh_buffer_of(s);
	fh_lock_acquire(&b->lock);
	if (fh_gc_is_buffered(s)) {
		fh_buffer_unlink(b, s);
	}
	fh_lock_release(&b->lock);
}

void fh_gc_minit(void) {
	for (int i = 0; i < FH_BUFFERS; i++) {
		fh_lock_init(&fh_buffers[i].lock);
	}
}

typedef struct {
	fh_shared **list; /* one reference held on each */
	uint8_t *live;    /* 0 garbage, 1 alive, 2 found to be alive in step 3 */
	uint32_t count, size;
	/* what is left to do for the functions that may run user code */
	uint32_t next_destructor, next_store, next_value, next_release;
	HashTable *stores;
	uint32_t garbage;
	bool bailout;
} fh_gc;

/* Takes over a reference. */
static void fh_gc_add(fh_gc *gc, fh_shared *s) {
	if (gc->count == gc->size) {
		gc->size *= 2;
		gc->list = perealloc(gc->list, gc->size * sizeof(*gc->list), 1);
	}
	gc->list[gc->count++] = s;
	s->gc_index = gc->count;
	s->gc_internal = 0;
}

static void fh_gc_visit(fh_shared *s, void *arg) {
	fh_gc *gc = arg;
	if (!s->gc_index) {
		fh_shared_addref(s);
		fh_gc_add(gc, s);
	}
	s->gc_internal++;
}

static void fh_gc_recount(fh_shared *s, void *arg) {
	if (s->gc_index && !((fh_gc *) arg)->live[s->gc_index - 1]) {
		s->gc_internal++;
	}
}

typedef struct {
	fh_gc *gc;
	uint32_t *stack, depth;
	uint8_t mark;
} fh_gc_marker;

static void fh_gc_mark(fh_shared *s, void *arg) {
	fh_gc_marker *m = arg;
	if (s->gc_index && !m->gc->live[s->gc_index - 1]) {
		m->gc->live[s->gc_index - 1] = m->mark;
		m->stack[m->depth++] = s->gc_index - 1;
	}
}

static void fh_gc_lock_object(fh_shared *s) {
	fh_lock_acquire(&s->lock);
	if (s->queue) {
		/* What is added from now on belongs to somebody who has a handle. */
		fh_queue_gather(s);
	}
	if (s->thread) {
		fh_worker_pause(s->thread);
	}
}

static void fh_gc_unlock_object(fh_shared *s) {
	if (s->thread) {
		fh_worker_resume(s->thread);
	}
	fh_lock_release(&s->lock);
}

/* The object is locked. */
static void fh_gc_children(fh_shared *s, void (*fn)(fh_shared *, void *), void *arg) {
	zval *v;
	ZEND_HASH_FOREACH_VAL(&s->props, v) {
		fh_value_each_object(v, fn, arg);
	} ZEND_HASH_FOREACH_END();
	fh_value_each_object(&s->run, fn, arg);
	if (s->thread) {
		fh_worker_each_task(s->thread, fn, arg);
	}
}

static void fh_gc_found(fh_shared *s, void *arg) {
	*(bool *) arg = true;
}

/* Somebody else may be about to load shared objects from this value. */
static bool fh_gc_in_use(const zval *v) {
	bool found = false;
	if (!fh_value_is_exclusive(v)) {
		fh_value_each_object(v, fh_gc_found, &found);
	}
	return found;
}

/* True if nothing but slots of locked objects refers to s. */
static bool fh_gc_is_garbage(fh_shared *s) {
	zval *v;
	if (atomic_load_explicit(&s->refs, memory_order_acquire) != s->gc_internal + 1
	 || (atomic_load_explicit(&s->excl_owner, memory_order_relaxed) && !s->queue)) {
		return false;
	}
	ZEND_HASH_FOREACH_VAL(&s->props, v) {
		if (fh_gc_in_use(v)) {
			return false;
		}
	} ZEND_HASH_FOREACH_END();
	return !fh_gc_in_use(&s->run);
}

#ifdef FH_TSAN
static int fh_gc_compare(const void *a, const void *b) {
	uintptr_t x = *(const uintptr_t *) a, y = *(const uintptr_t *) b;
	return (x > y) - (x < y);
}
#endif

/* {{{ everything that may run user code
 *
 * A fatal error there must not leave the collector locked. These functions keep
 * their position in gc, so they can go on after one. */
static void fh_gc_guard(void (*fn)(fh_gc *), fh_gc *gc) {
	bool releasing = FHG(releasing);
	volatile bool again;
	do {
		again = false;
		zend_try {
			fn(gc);
		} zend_catch {
			gc->bailout = again = true;
			FHG(releasing) = releasing;
		} zend_end_try();
	} while (again);
}

/* A destructor may bring objects back to life, so only run them now and look
 * again next time. */
static void fh_gc_run_destructors(fh_gc *gc) {
	while (gc->next_destructor < gc->count && !gc->bailout) {
		uint32_t i = gc->next_destructor++;
		fh_shared *s = gc->list[i];
		if (gc->live[i] || !(s->cls->flags & FH_CLS_DESTRUCTOR)) {
			continue;
		}
		zend_object *obj = fh_shared_handle(s);
		if (!obj) {
			zend_clear_exception();
			atomic_store_explicit(&s->destructed, true, memory_order_release);
		} else {
			if (!atomic_exchange_explicit(&s->destructed, true, memory_order_acq_rel)) {
				zend_objects_destroy_object(obj);
			}
			OBJ_RELEASE(obj);
		}
	}
}

static void fh_gc_free_stores(fh_gc *gc) {
	for (; gc->next_store < gc->garbage; gc->next_store++, gc->next_value = 0) {
		HashTable *ht = &gc->stores[gc->next_store];
		while (gc->next_value < ht->nNumUsed) {
			uint32_t i = gc->next_value++;
			fh_value_free(HT_IS_PACKED(ht) ? &ht->arPacked[i] : &ht->arData[i].val);
		}
		zend_hash_destroy(ht);
	}
}

static void fh_gc_release(fh_gc *gc) {
	while (gc->next_release < gc->count) {
		fh_shared_release(gc->list[gc->next_release++]);
	}
}
/* }}} */

/* Returns true if destructors were called and it is worth trying again. */
static bool fh_gc_collect(fh_gc_mode mode, zend_long *collected) {
	/* Also keeps a collection from starting another one. */
	if (fh_gc_disabled || pthread_mutex_trylock(&fh_gc_lock) != 0) {
		return false;
	}

	fh_gc gc = {0};
	gc.size = 1024;
	gc.list = pemalloc(gc.size * sizeof(*gc.list), 1);
	for (int i = 0; i < FH_BUFFERS; i++) {
		struct fh_buffer *b = &fh_buffers[i];
		fh_lock_acquire(&b->lock);
		while (b->first) {
			fh_shared *s = b->first;
			/* 0 means that its last owner is about to free it. As long as it is in the
			 * buffer, that owner has to wait for our lock. */
			uint32_t refs = atomic_load_explicit(&s->refs, memory_order_relaxed);
			while (refs && !atomic_compare_exchange_weak_explicit(&s->refs, &refs, refs + 1, memory_order_acquire, memory_order_relaxed));
			fh_buffer_unlink(b, s);
			if (refs) {
				fh_gc_add(&gc, s);
			}
		}
		fh_lock_release(&b->lock);
	}

	if (mode == FH_GC_EXIT) {
		zend_object *obj;
		ZEND_HASH_FOREACH_PTR(&FHG(handles), obj) {
			if (!fh_from_obj(obj)->detached) {
				fh_gc_visit(fh_from_obj(obj)->shared, &gc);
			}
		} ZEND_HASH_FOREACH_END();
	}

	/* 1. everything reachable, and how often it is referenced from within */
	for (uint32_t i = 0; i < gc.count; i++) {
		fh_shared *s = gc.list[i];
		fh_gc_lock_object(s);
		fh_gc_children(s, fh_gc_visit, &gc);
		fh_gc_unlock_object(s);
	}

#ifdef FH_TSAN
	/* Step 3 may take the locks in any order, because only one collector exists
	 * and nobody else takes two. ThreadSanitizer cannot know that. */
	qsort(gc.list, gc.count, sizeof(*gc.list), fh_gc_compare);
	for (uint32_t i = 0; i < gc.count; i++) {
		gc.list[i]->gc_index = i + 1;
	}
#endif

	/* 2. what is referenced from outside is alive, and so are its children. This
	 * is a guess, but it keeps step 3 short. */
	gc.live = pecalloc(gc.count + 1, 1, 1);
	fh_gc_marker marker = { .gc = &gc, .mark = 1, .stack = pemalloc((gc.count + 1) * sizeof(uint32_t), 1) };
	for (uint32_t i = 0; i < gc.count; i++) {
		fh_shared *s = gc.list[i];
		if (atomic_load_explicit(&s->refs, memory_order_acquire) != s->gc_internal + 1) {
			fh_gc_mark(s, &marker);
		}
		while (marker.depth) {
			fh_shared *parent = gc.list[marker.stack[--marker.depth]];
			fh_gc_lock_object(parent);
			fh_gc_children(parent, fh_gc_mark, &marker);
			fh_gc_unlock_object(parent);
		}
	}

	/* 3. lock all suspects and make sure. Nobody else ever holds the locks of two
	 * objects, so this cannot block for good. */
	bool destructors = false;
	uint32_t suspects = 0;
	for (uint32_t i = 0; i < gc.count; i++) {
		suspects += gc.live[i] ? 0 : gc.list[i]->thread ? 2 : 1;
	}
#ifdef FH_TSAN
	/* ThreadSanitizer hangs when a thread holds more than 64 locks. */
	if (suspects > 60) {
		suspects = 0;
	}
#endif
	if (suspects) {
		for (uint32_t i = 0; i < gc.count; i++) {
			if (!gc.live[i]) {
				fh_gc_lock_object(gc.list[i]);
				gc.list[i]->gc_internal = 0;
			}
		}
		/* References may have moved from a slot to a handle since step 1, so only
		 * what is in the slots now counts. */
		if (mode == FH_GC_EXIT) {
			zend_object *obj;
			ZEND_HASH_FOREACH_PTR(&FHG(handles), obj) {
				if (!fh_from_obj(obj)->detached) {
					fh_gc_recount(fh_from_obj(obj)->shared, &gc);
				}
			} ZEND_HASH_FOREACH_END();
		}
		for (uint32_t i = 0; i < gc.count; i++) {
			if (!gc.live[i]) {
				fh_gc_children(gc.list[i], fh_gc_recount, &gc);
			}
		}
		marker.mark = 2;
		for (uint32_t i = 0; i < gc.count; i++) {
			if (!gc.live[i] && !fh_gc_is_garbage(gc.list[i])) {
				fh_gc_mark(gc.list[i], &marker);
				while (marker.depth) {
					fh_gc_children(gc.list[marker.stack[--marker.depth]], fh_gc_mark, &marker);
				}
			}
		}
		for (uint32_t i = 0; i < gc.count; i++) {
			fh_shared *s = gc.list[i];
			if (!gc.live[i]) {
				gc.garbage++;
				destructors |= (s->cls->flags & FH_CLS_DESTRUCTOR) && !atomic_load_explicit(&s->destructed, memory_order_relaxed);
			}
		}

		/* 4. cut the cycles by emptying the stores */
		if (gc.garbage && !destructors) {
			gc.stores = pemalloc(gc.garbage * sizeof(HashTable), 1);
			for (uint32_t i = 0, n = 0; i < gc.count; i++) {
				if (!gc.live[i]) {
					fh_shared *s = gc.list[i];
					memcpy(&gc.stores[n++], &s->props, sizeof(HashTable));
					zend_hash_init(&s->props, 0, NULL, NULL, 1);
					atomic_fetch_add_explicit(&s->version, 1, memory_order_release);
					atomic_store_explicit(&s->count, 0, memory_order_release);
				}
			}
		}
		for (uint32_t i = 0; i < gc.count; i++) {
			if (gc.live[i] != 1) {
				fh_gc_unlock_object(gc.list[i]);
			}
		}

		if (gc.stores) {
			*collected = gc.garbage;
			for (uint32_t i = 0; i < gc.count; i++) {
				if (!gc.live[i] && gc.list[i]->thread) {
					fh_worker_drop_tasks(gc.list[i]->thread);
				}
			}
			fh_gc_guard(fh_gc_free_stores, &gc);
			free(gc.stores);
		} else if (destructors && FHG(active)) {
			fh_gc_guard(fh_gc_run_destructors, &gc);
		}
		for (uint32_t i = 0; i < gc.count; i++) {
			if (gc.live[i] == 2 || (!gc.live[i] && !gc.stores)) {
				fh_buffer_add(gc.list[i]);
			}
		}
	}
	free(marker.stack);

	for (uint32_t i = 0; i < gc.count; i++) {
		gc.list[i]->gc_index = 0;
	}
	fh_gc_guard(fh_gc_release, &gc);

	/* Back off if most of it is alive anyway. */
	if (mode == FH_GC_AUTO && !destructors) {
		uint32_t threshold = atomic_load_explicit(&fh_threshold, memory_order_relaxed);
		if ((uint32_t) *collected < threshold / 10) {
			threshold = MIN(threshold * 2, 1u << 30);
		} else if (threshold > 10000) {
			threshold /= 2;
		}
		atomic_store_explicit(&fh_threshold, threshold, memory_order_relaxed);
	}

	free(gc.live);
	free(gc.list);
	pthread_mutex_unlock(&fh_gc_lock);
	if (gc.bailout) {
		zend_bailout();
	}
	return destructors && FHG(active);
}

zend_long fh_gc_run(fh_gc_mode mode) {
	zend_long collected = 0;
	if (fh_gc_collect(mode, &collected)) {
		/* Only once: destructors could create new garbage forever. */
		fh_gc_collect(mode, &collected);
	}
	return collected;
}

void fh_gc_mshutdown(void) {
	for (int i = 0; i < FH_BUFFERS; i++) {
		fh_buffers[i].first = NULL;
		fh_buffers[i].count = 0;
	}
}
