/*
 * Fhreads\Queue: a queue for any number of producers and consumers.
 *
 * The elements are members of the store like any others, but in two parts, so that
 * producers and consumers rarely meet: producers append to the list "fresh" under a
 * lock of its own, consumers take from the store. When that is empty they exchange the
 * two tables. Whoever else locks the store (count(), foreach, clone, the collector, ...)
 * finds everything in it: fh_store_lock() calls fh_queue_gather() first. So nothing
 * outside of this file has to know about the second part. What PHP code could do to
 * change the store in another way is forbidden by fh_sealed_handlers.
 *
 * Locks: the store lock before our own. Only the first element may be taken with the
 * store lock alone and only an element be appended with our lock alone, everything else
 * needs both.
 *
 * Who finds the queue empty (or full) watches it for a moment and then goes to sleep in a
 * list. No wake-up gets lost, because the following is true whenever nobody holds a lock:
 *
 *   If somebody sleeps on a side that could go on, then one thread of that side is awake
 *   and on its way to the locks (waking > 0).
 *
 * A thread goes to sleep with both locks held and after it has seen that its side cannot
 * go on. So whoever changes that afterwards sees it, no matter which of the locks he
 * holds. A thread that was woken wakes the next one if there is more to do, even if it
 * gives up itself.
 */
#include "../php_fhreads.h"

typedef enum { FH_TAKE, FH_PUT } fh_side;

struct _fh_queue {
	/* rarely changes */
	_Atomic uint32_t capacity; /* UINT32_MAX if unbounded */
	bool closed;
	struct {
		_Atomic uint32_t asleep;  /* threads in the list, may be read with either lock */
		_Atomic int8_t score;     /* see fh_spin_begin() */
		uint32_t waking;          /* taken from the list, but not back at the locks yet */
		fh_sleeper *head, *tail;
	} sides[2];
	uint32_t forks;            /* fh_forks when the lists were valid */

	/* changes with every put() */
	fh_lock lock;
	_Atomic uint32_t pending;  /* elements in fresh */
	uint32_t room;             /* so many can be added without looking at the store */
	HashTable fresh;
};

static zend_always_inline uint32_t fh_load(const _Atomic uint32_t *v) {
	return atomic_load_explicit(v, memory_order_relaxed);
}

static zend_always_inline void fh_set(_Atomic uint32_t *v, uint32_t value) {
	atomic_store_explicit(v, value, memory_order_relaxed);
}

fh_queue *fh_queue_new(const fh_queue *from) {
	fh_queue *q = pecalloc(1, sizeof(*q), 1);
	atomic_init(&q->capacity, from ? fh_load(&from->capacity) : UINT32_MAX);
	q->closed = from && from->closed;
	q->forks = fh_forks;
	fh_lock_init(&q->lock);
	zend_hash_init(&q->fresh, 0, NULL, NULL, 1);
	return q;
}

void fh_queue_free(fh_queue *q) {
	zend_hash_destroy(&q->fresh);
	fh_lock_destroy(&q->lock);
	free(q);
}

/* Exact with both locks. Otherwise it is a hint, but with one of them it only errs in
 * one direction: consumers see at least their own part, and to producers the queue
 * looks no emptier than it is. */
static zend_always_inline bool fh_queue_ready(fh_shared *s, fh_side side) {
	uint64_t count = (uint64_t) fh_load(&s->count) + fh_load(&s->queue->pending);
	return side == FH_TAKE ? count > 0 : count < fh_load(&s->queue->capacity);
}

static zend_always_inline void fh_queue_lock(fh_queue *q) {
	fh_lock_acquire(&q->lock);
	if (UNEXPECTED(q->forks != fh_forks)) {
		/* The threads that slept here do not exist in this process. */
		q->forks = fh_forks;
		for (int side = FH_TAKE; side <= FH_PUT; side++) {
			q->sides[side].head = q->sides[side].tail = NULL;
			q->sides[side].waking = 0;
			fh_set(&q->sides[side].asleep, 0);
		}
	}
}

/* {{{ sleepers; our lock is held */
static void fh_queue_append(fh_queue *q, fh_side side, fh_sleeper *w, bool front) {
	if (front || !q->sides[side].head) {
		w->next = q->sides[side].head;
		q->sides[side].head = w;
		if (!w->next) {
			q->sides[side].tail = w;
		}
	} else {
		q->sides[side].tail->next = w;
		q->sides[side].tail = w;
	}
	fh_set(&q->sides[side].asleep, fh_load(&q->sides[side].asleep) + 1);
}

/* Returns false if w is not in the list any more. */
static bool fh_queue_remove(fh_queue *q, fh_side side, fh_sleeper *w) {
	fh_sleeper *prev = NULL, *p = q->sides[side].head;
	while (p && p != w) {
		prev = p;
		p = p->next;
	}
	if (!p) {
		return false;
	}
	if (prev) {
		prev->next = w->next;
	} else {
		q->sides[side].head = w->next;
	}
	if (q->sides[side].tail == w) {
		q->sides[side].tail = prev;
	}
	fh_set(&q->sides[side].asleep, fh_load(&q->sides[side].asleep) - 1);
	return true;
}

/* Adds the thread to the list of those that fh_queue_wake() has to wake. */
static void fh_queue_pick(fh_queue *q, fh_side side, fh_sleeper **list) {
	fh_sleeper *w = q->sides[side].head;
	fh_queue_remove(q, side, w);
	q->sides[side].waking++;
	w->next = *list;
	*list = w;
}

static fh_sleeper *fh_queue_next(fh_shared *s) {
	fh_queue *q = s->queue;
	fh_sleeper *list = NULL;
	for (int side = FH_TAKE; side <= FH_PUT; side++) {
		if (q->sides[side].head && !q->sides[side].waking && fh_queue_ready(s, side)) {
			fh_queue_pick(q, side, &list);
		}
	}
	return list;
}

/* Without a lock. They cannot vanish before, see fh_queue_enter(). */
static zend_always_inline void fh_queue_wake(fh_shared *s, fh_sleeper *list) {
	while (UNEXPECTED(list)) {
		fh_sleeper *w = list;
		list = w->next;
		fh_wake(fh_shared_monitor(s), w);
	}
}

static zend_always_inline bool fh_queue_has_sleepers(fh_queue *q) {
	return fh_load(&q->sides[FH_TAKE].asleep) || fh_load(&q->sides[FH_PUT].asleep);
}
/* }}} */

/* {{{ elements */
static zend_always_inline void fh_queue_add(fh_queue *q, zval *stored) {
	zend_hash_next_index_insert_new(&q->fresh, stored);
	fh_set(&q->pending, zend_hash_num_elements(&q->fresh));
}

/* Moves everything to the store; both locks are held. */
static void fh_queue_refill(fh_shared *s) {
	fh_queue *q = s->queue;
	if (!zend_hash_num_elements(&q->fresh)) {
		return;
	}
	if (EXPECTED(!zend_hash_num_elements(&s->props))) {
		HashTable empty = s->props;
		s->props = q->fresh;
		q->fresh = empty;
	} else {
		zval *v;
		ZEND_HASH_FOREACH_VAL(&q->fresh, v) {
			zend_hash_next_index_insert_new(&s->props, v);
		} ZEND_HASH_FOREACH_END();
	}
	zend_hash_clean(&q->fresh); /* no destructor, only resets the table */
	fh_store_changed(s);
	fh_set(&q->pending, 0);
}

void fh_queue_gather(fh_shared *s) {
	if (fh_load(&s->queue->pending)) {
		fh_queue_lock(s->queue);
		fh_queue_refill(s);
		fh_lock_release(&s->queue->lock);
	}
}
/* }}} */

/* {{{ waiting */
static void fh_queue_lock_all(fh_shared *s) {
	fh_lock_acquire(&s->lock);
	fh_queue_lock(s->queue);
}

static void fh_queue_unlock_all(fh_shared *s) {
	fh_sleeper *list = fh_queue_next(s);
	fh_lock_release(&s->queue->lock);
	fh_lock_release(&s->lock);
	fh_queue_wake(s, list);
}

/* Watches the queue without a lock. Returns true if trying again is worthwhile. */
static bool fh_queue_spin(fh_shared *s, fh_side side) {
	_Atomic int8_t *score = &s->queue->sides[side].score;
	uint32_t rounds = fh_spin_begin(score);
	for (uint32_t i = 0; i < rounds; i++) {
		if (fh_queue_ready(s, side)) {
			fh_spin_end(score, true);
			return true;
		}
		fh_spin_pause(i);
	}
	if (rounds) {
		fh_spin_end(score, false);
	}
	return false;
}

/* Waits until an element can be taken or added and returns with both locks held; false
 * if that is not the case. */
static zend_never_inline bool fh_queue_enter(fh_shared *s, fh_side side, bool limited, zend_long timeout) {
	fh_queue *q = s->queue;
	uint64_t deadline = limited && timeout > 0 ? fh_deadline(timeout) : 0;
	bool wait = !limited || timeout > 0, front = false;
	fh_monitor *m = fh_shared_monitor(s); /* where we sleep and kill() finds us */

	fh_queue_lock_all(s);
	while (!fh_queue_ready(s, side) && !q->closed && wait) {
		fh_sleeper self;
		fh_sleeper_init(&self);
		/* Who was woken in vain does not have to queue up again. */
		fh_queue_append(q, side, &self, front);
		fh_lock_release(&q->lock);
		fh_lock_release(&s->lock);

		wait = fh_sleep(m, &self, deadline, false);
		fh_queue_lock_all(s);
		if (!wait && !fh_queue_remove(q, side, &self)) {
			/* Somebody has picked us before we got the locks and is about to say so. */
			fh_queue_unlock_all(s);
			fh_sleep(m, &self, 0, true);
			fh_queue_lock_all(s);
			q->sides[side].waking--;
		} else if (wait) {
			q->sides[side].waking--;
		}
		fh_sleeper_destroy(&self);
		front = true;
	}
	return fh_queue_ready(s, side) && !(side == FH_PUT && q->closed);
}
/* }}} */

/* The common cases, each with the lock of its own side only. */
static zend_always_inline bool fh_queue_try_put(fh_shared *s, zval *stored) {
	fh_queue *q = s->queue;
	fh_sleeper *list = NULL;

	fh_queue_lock(q);
	if (UNEXPECTED(!q->room)) {
		/* Only we add elements, so there is at least so much room from now on. */
		uint64_t count = (uint64_t) fh_load(&s->count) + fh_load(&q->pending);
		uint32_t capacity = fh_load(&q->capacity);
		q->room = count < capacity ? capacity - (uint32_t) count : 0;
	}
	if (UNEXPECTED(!q->room || q->closed)) {
		fh_lock_release(&q->lock);
		return false;
	}
	q->room--;
	fh_queue_add(q, stored);
	if (UNEXPECTED(fh_queue_has_sleepers(q))) {
		list = fh_queue_next(s);
	}
	fh_lock_release(&q->lock);
	fh_queue_wake(s, list);
	return true;
}

static zend_always_inline bool fh_queue_try_take(fh_shared *s, fh_member *m, uint64_t *version) {
	fh_queue *q = s->queue;
	fh_sleeper *list = NULL;

	fh_lock_acquire(&s->lock);
	if (!zend_hash_num_elements(&s->props)) {
		fh_queue_gather(s);
		if (!zend_hash_num_elements(&s->props)) {
			fh_lock_release(&s->lock);
			return false;
		}
	}
	*version = fh_store_take_locked(s, false, m);
	if (UNEXPECTED(fh_queue_has_sleepers(q))) {
		fh_queue_lock(q);
		list = fh_queue_next(s);
		fh_lock_release(&q->lock);
	}
	fh_lock_release(&s->lock);
	fh_queue_wake(s, list);
	return true;
}

/* So often a thread may lose the race after it has seen that it could go on. */
#define FH_QUEUE_TRIES 8

fh_put_result fh_queue_put(fh_object *o, zval *value, bool limited, zend_long timeout) {
	fh_shared *s = o->shared;
	fh_queue *q = s->queue;
	zval stored;

	/* Before anything is locked, because this may run user code and throw. */
	ZVAL_DEREF(value);
	if (UNEXPECTED(!fh_store_prepare(s, value, &stored))) {
		return FH_PUT_FAILED;
	}
	for (int i = 0; i < FH_QUEUE_TRIES; i++) {
		if (EXPECTED(fh_queue_try_put(s, &stored))) {
			return FH_PUT_OK;
		}
		if ((limited && !timeout) || !fh_queue_spin(s, FH_PUT)) {
			break;
		}
	}

	fh_put_result result = FH_PUT_OK;
	if (fh_queue_enter(s, FH_PUT, limited, timeout)) {
		fh_queue_add(q, &stored);
		q->room = 0;
	} else {
		result = q->closed ? FH_PUT_CLOSED : FH_PUT_TIMEOUT;
	}
	fh_queue_unlock_all(s);
	if (result != FH_PUT_OK) {
		fh_value_free(&stored);
	}
	return result;
}

void fh_queue_take(fh_object *o, zval *value, bool limited, zend_long timeout) {
	fh_shared *s = o->shared;
	fh_member m;
	uint64_t version;

	for (int i = 0; i < FH_QUEUE_TRIES; i++) {
		if (EXPECTED(fh_queue_try_take(s, &m, &version))) {
			fh_store_deliver(o, &m, version, value);
			return;
		}
		if ((limited && !timeout) || !fh_queue_spin(s, FH_TAKE)) {
			break;
		}
	}

	bool found = fh_queue_enter(s, FH_TAKE, limited, timeout);
	if (found) {
		if (!zend_hash_num_elements(&s->props)) {
			fh_queue_refill(s);
		}
		version = fh_store_take_locked(s, false, &m);
	}
	fh_queue_unlock_all(s);
	if (found) {
		fh_store_deliver(o, &m, version, value);
	} else {
		ZVAL_NULL(value);
	}
}

/* Lets everybody look again. */
static void fh_queue_unlock_and_wake_all(fh_shared *s) {
	fh_queue *q = s->queue;
	fh_sleeper *list = NULL;
	for (int side = FH_TAKE; side <= FH_PUT; side++) {
		while (q->sides[side].head) {
			fh_queue_pick(q, side, &list);
		}
	}
	fh_lock_release(&q->lock);
	fh_lock_release(&s->lock);
	fh_queue_wake(s, list);
}

void fh_queue_close(fh_shared *s) {
	fh_queue_lock_all(s);
	s->queue->closed = true;
	fh_queue_unlock_and_wake_all(s);
}

void fh_queue_set_capacity(fh_shared *s, zend_long capacity) {
	fh_queue_lock_all(s);
	fh_set(&s->queue->capacity, capacity == 0 || capacity > UINT32_MAX ? UINT32_MAX : (uint32_t) capacity);
	s->queue->room = 0;
	fh_queue_unlock_and_wake_all(s);
}
