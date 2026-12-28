/*
 * Locks, monitors and the integer handles behind Mutex and Cond.
 */
#include "../php_fhreads.h"

#include <errno.h>
#include <time.h>


#if defined(__linux__) && !defined(FH_TSAN)
# include <linux/futex.h>
# include <sys/syscall.h>
# include <unistd.h>

/* {{{ store lock (three state futex mutex, Drepper's "mutex2" with spinning) */
void fh_lock_wait(fh_lock *l) {
	/* Critical sections are tens of nanoseconds, so it is usually free again
	 * before a system call would even have started. */
	for (int i = 0; i < 64; i++) {
		uint32_t expected = 0;
		if (atomic_load_explicit(l, memory_order_relaxed) == 0
		 && atomic_compare_exchange_weak_explicit(l, &expected, 1, memory_order_acquire, memory_order_relaxed)) {
			return;
		}
		fh_cpu_relax();
	}
	while (atomic_exchange_explicit(l, 2, memory_order_acquire) != 0) {
		syscall(SYS_futex, l, FUTEX_WAIT_PRIVATE, 2, NULL, NULL, 0);
	}
}

void fh_lock_wake(fh_lock *l) {
	syscall(SYS_futex, l, FUTEX_WAKE_PRIVATE, 1, NULL, NULL, 0);
}
/* }}} */
#endif

/* {{{ monotonic clock conditions */
void fh_cond_init(pthread_cond_t *cond) {
#ifdef __APPLE__
	pthread_cond_init(cond, NULL);
#else
	pthread_condattr_t attr;
	pthread_condattr_init(&attr);
	pthread_condattr_setclock(&attr, CLOCK_MONOTONIC);
	pthread_cond_init(cond, &attr);
	pthread_condattr_destroy(&attr);
#endif
}

uint64_t fh_now_us(void) {
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t) ts.tv_sec * 1000000u + (uint64_t) ts.tv_nsec / 1000u;
}

/* deadline in microseconds of fh_now_us(), 0 waits forever */
static int fh_cond_wait_until(pthread_cond_t *cond, pthread_mutex_t *mutex, uint64_t deadline) {
	if (!deadline) {
		return pthread_cond_wait(cond, mutex);
	}
#ifdef __APPLE__
	uint64_t now = fh_now_us();
	if (now >= deadline) {
		return ETIMEDOUT;
	}
	struct timespec rel = {
		.tv_sec = (time_t) ((deadline - now) / 1000000u),
		.tv_nsec = (long) ((deadline - now) % 1000000u) * 1000,
	};
	return pthread_cond_timedwait_relative_np(cond, mutex, &rel);
#else
	struct timespec abs = {
		.tv_sec = (time_t) (deadline / 1000000u),
		.tv_nsec = (long) (deadline % 1000000u) * 1000,
	};
	return pthread_cond_timedwait(cond, mutex, &abs);
#endif
}

uint64_t fh_deadline(zend_long timeout) {
	if (timeout <= 0) {
		return 0;
	}
	uint64_t now = fh_now_us();
	return (uint64_t) timeout > UINT64_MAX / 4 ? 0 : now + (uint64_t) timeout;
}

int fh_cond_wait(pthread_cond_t *cond, pthread_mutex_t *mutex, zend_long timeout) {
	return fh_cond_wait_until(cond, mutex, fh_deadline(timeout));
}
/* }}} */

/* {{{ monitor
 *
 * The lock is one word. Threads that find it taken spin for a moment, because PHP
 * code inside synchronized() often takes less time than a system call, and then
 * sleep in one of a few queues that all monitors share (a parking lot):
 *
 *   FH_LOCKED  somebody owns the monitor
 *   FH_PARKED  threads sleep in the queue. Only changes while the lot is locked.
 *   FH_AWAKE   a thread is on its way to get the lock although others sleep, so
 *              releasing it need not wake another one. Such a thread clears the bit
 *              when it has the lock or, with the lot locked, when it goes to sleep;
 *              if the monitor is taken then, its owner sees FH_PARKED alone and
 *              wakes somebody. A bit that is cleared too early costs one wake-up.
 *
 * Whoever comes first gets a released monitor. That saves most of the switches
 * between threads, but could go on forever at the expense of those who sleep. So
 * once per millisecond the first in the queue becomes the owner directly.
 *
 * notify() wakes nobody who sleeps: it moves the threads to the queue of the lock,
 * which they need next anyway. They start once the monitor is released. */
#define FH_LOCKED 1u
#define FH_PARKED 2u
#define FH_AWAKE  4u

#define FH_FAIR_US   1000
#define FH_FAIR_MASK 63 /* how many releases may pass before looking at the clock */

typedef struct _fh_waiter {
	struct _fh_waiter *next; /* in wait() guarded by the monitor, then by the lot */
	fh_monitor *monitor;
	pthread_cond_t cond;
	atomic_bool signaled;    /* notify() was called */
	bool asleep;             /* guarded by the lot, as is the rest */
	bool parked;             /* in the queue for the lock, or removed by its owner */
	enum { FH_ASLEEP, FH_RETRY, FH_OWNER } wake;
} fh_waiter;

struct _fh_monitor {
	atomic_uint word;
	/* Is spinning worth it? See fh_spin_begin(). */
	_Atomic int8_t lock_score, wait_score;
	_Atomic uintptr_t owner;
	/* only touched by the owner */
	uint32_t depth;
	uint32_t unfair;
	fh_waiter *head, *tail;  /* in wait(), FIFO, so notifyOne() is fair */
	atomic_uint waiters;
	uint32_t forks;          /* fh_forks when head and tail were valid */
	/* guarded by the lot */
	uint32_t lot_forks;      /* the same for FH_PARKED and FH_AWAKE */
	uint64_t fair_at;
};

#define FH_MONITOR_LOTS 64
typedef struct {
	pthread_mutex_t mutex;
	fh_waiter *head, *tail;
} fh_monitor_lot;
static fh_monitor_lot fh_monitor_lots[FH_MONITOR_LOTS] = { [0 ... FH_MONITOR_LOTS - 1] = { PTHREAD_MUTEX_INITIALIZER, NULL, NULL } };

/* fork() so far, counted in the child. What refers to other threads is void then. */
uint32_t fh_forks;

static fh_monitor_lot *fh_lot_lock(fh_monitor *m) {
	fh_monitor_lot *lot = &fh_monitor_lots[((uintptr_t) m >> 7) % FH_MONITOR_LOTS];
	pthread_mutex_lock(&lot->mutex);
	if (UNEXPECTED(m->lot_forks != fh_forks)) {
		m->lot_forks = fh_forks;
		atomic_fetch_and_explicit(&m->word, FH_LOCKED, memory_order_relaxed);
	}
	return lot;
}

fh_monitor *fh_monitor_new(void) {
	fh_monitor *m = calloc(1, sizeof(*m));
	if (m) {
		m->forks = m->lot_forks = fh_forks;
	}
	return m;
}

void fh_monitor_free(fh_monitor *m) {
	free(m);
}

/* {{{ spinning */
uint32_t fh_spin_begin(_Atomic int8_t *score) {
	int8_t value = atomic_load_explicit(score, memory_order_relaxed);
	if (value < 0) {
		atomic_store_explicit(score, value + 1, memory_order_relaxed);
		return 0;
	}
	return FH_SPIN_ROUNDS;
}

void fh_spin_end(_Atomic int8_t *score, bool success) {
	int8_t value = atomic_load_explicit(score, memory_order_relaxed);
	if (success) {
		value = value < 14 ? value + 2 : 16;
	} else {
		value = value > 0 ? value - 1 : -15;
	}
	atomic_store_explicit(score, value, memory_order_relaxed);
}
/* }}} */

/* {{{ parking; the lot is locked in all of these functions */
static void fh_park_add(fh_monitor_lot *lot, fh_monitor *m, fh_waiter *w, bool front) {
	w->monitor = m;
	w->wake = FH_ASLEEP;
	w->parked = true;
	if (front) {
		w->next = lot->head;
		lot->head = w;
		if (!lot->tail) {
			lot->tail = w;
		}
	} else {
		w->next = NULL;
		if (lot->tail) {
			lot->tail->next = w;
		} else {
			lot->head = w;
		}
		lot->tail = w;
	}
}

/* Removes the first thread waiting for m; *more tells if there are others. */
static fh_waiter *fh_park_take(fh_monitor_lot *lot, fh_monitor *m, bool *more) {
	fh_waiter *prev = NULL, *w = lot->head;
	*more = false;
	while (w && w->monitor != m) {
		prev = w;
		w = w->next;
	}
	if (!w) {
		return NULL;
	}
	if (prev) {
		prev->next = w->next;
	} else {
		lot->head = w->next;
	}
	if (lot->tail == w) {
		lot->tail = prev;
	}
	for (fh_waiter *other = w->next; other && !*more; other = other->next) {
		*more = other->monitor == m;
	}
	return w;
}
/* }}} */

/* Gives up the lock while others sleep or are about to get it. */
static zend_never_inline void fh_monitor_release_slow(fh_monitor *m) {
	uint32_t word = atomic_load_explicit(&m->word, memory_order_relaxed);
	while (!(word & FH_PARKED) || ((word & FH_AWAKE) && (++m->unfair & FH_FAIR_MASK))) {
		if (atomic_compare_exchange_weak_explicit(&m->word, &word, word & ~FH_LOCKED, memory_order_release, memory_order_relaxed)) {
			return;
		}
	}

	uint64_t now = fh_now_us();
	uint32_t clear = FH_LOCKED, set = 0;
	fh_waiter *w = NULL;
	bool more = true;

	fh_monitor_lot *lot = fh_lot_lock(m);
	word = atomic_load_explicit(&m->word, memory_order_relaxed);
	if (now >= m->fair_at) {
		if ((w = fh_park_take(lot, m, &more))) {
			w->wake = FH_OWNER;
			clear = 0;
			m->fair_at = now + FH_FAIR_US;
		}
	} else if (!(word & FH_AWAKE)) {
		if ((w = fh_park_take(lot, m, &more))) {
			w->wake = FH_RETRY;
			set = FH_AWAKE;
		}
	}
	if (!more) {
		clear |= FH_PARKED;
	}
	while (!atomic_compare_exchange_weak_explicit(&m->word, &word, (word & ~clear) | set, memory_order_release, memory_order_relaxed));
	if (w) {
		pthread_cond_signal(&w->cond);
	}
	pthread_mutex_unlock(&lot->mutex);
}

static zend_always_inline void fh_monitor_release(fh_monitor *m) {
	uint32_t expected = FH_LOCKED;
	atomic_store_explicit(&m->owner, 0, memory_order_relaxed);
	if (UNEXPECTED(!atomic_compare_exchange_strong_explicit(&m->word, &expected, 0, memory_order_release, memory_order_relaxed))) {
		fh_monitor_release_slow(m);
	}
}

/* awake: the caller was woken and is what FH_AWAKE stands for */
static zend_never_inline void fh_monitor_acquire_slow(fh_monitor *m, bool awake) {
	fh_waiter self;
	bool front = awake;

	pthread_cond_init(&self.cond, NULL);
	self.asleep = false;
	for (;;) {
		uint32_t word = atomic_load_explicit(&m->word, memory_order_relaxed);
		uint32_t rounds = fh_spin_begin(&m->lock_score);

		for (uint32_t i = 0; i < rounds; i++) {
			if (!(word & FH_LOCKED)) {
				if (atomic_compare_exchange_weak_explicit(&m->word, &word, (word | FH_LOCKED) & ~(awake ? FH_AWAKE : 0),
						memory_order_acquire, memory_order_relaxed)) {
					fh_spin_end(&m->lock_score, true);
					goto done;
				}
				continue;
			}
			if (!awake && (word & (FH_PARKED | FH_AWAKE)) == FH_PARKED) {
				if (!atomic_compare_exchange_weak_explicit(&m->word, &word, word | FH_AWAKE, memory_order_relaxed, memory_order_relaxed)) {
					continue;
				}
				awake = true;
			}
			fh_spin_pause(i);
			word = atomic_load_explicit(&m->word, memory_order_relaxed);
		}
		if (rounds) {
			fh_spin_end(&m->lock_score, false);
		}

		fh_monitor_lot *lot = fh_lot_lock(m);
		word = atomic_load_explicit(&m->word, memory_order_relaxed);
		for (;;) {
			uint32_t next = word & ~(awake ? FH_AWAKE : 0);
			next |= word & FH_LOCKED ? FH_PARKED : FH_LOCKED;
			if (atomic_compare_exchange_weak_explicit(&m->word, &word, next, memory_order_acquire, memory_order_relaxed)) {
				break;
			}
		}
		if (!(word & FH_LOCKED)) {
			pthread_mutex_unlock(&lot->mutex);
			break;
		}
		/* Who was woken before keeps the time: alone, it would never get a turn. */
		if (!(word & FH_PARKED) && !awake) {
			m->fair_at = fh_now_us() + FH_FAIR_US;
		}
		fh_park_add(lot, m, &self, front);
		while (self.wake == FH_ASLEEP) {
			pthread_cond_wait(&self.cond, &lot->mutex);
		}
		pthread_mutex_unlock(&lot->mutex);
		if (self.wake == FH_OWNER) {
			break;
		}
		awake = front = true;
	}
done:
	pthread_cond_destroy(&self.cond);
}

static zend_always_inline void fh_monitor_acquire(fh_monitor *m) {
	uint32_t expected = 0;
	if (UNEXPECTED(!atomic_compare_exchange_strong_explicit(&m->word, &expected, FH_LOCKED, memory_order_acquire, memory_order_relaxed))) {
		fh_monitor_acquire_slow(m, false);
	}
}

static zend_always_inline bool fh_monitor_owned(fh_monitor *m) {
	/* Only the owner can ever observe its own id here. */
	return atomic_load_explicit(&m->owner, memory_order_relaxed) == fh_self();
}

void fh_monitor_enter(fh_monitor *m) {
	if (!fh_monitor_owned(m)) {
		fh_monitor_acquire(m);
		atomic_store_explicit(&m->owner, fh_self(), memory_order_relaxed);
	}
	m->depth++;
}

void fh_monitor_leave(fh_monitor *m) {
	if (fh_monitor_owned(m) && --m->depth == 0) {
		fh_monitor_release(m);
	}
}

void fh_monitor_abandon(fh_monitor *m) {
	if (fh_monitor_owned(m)) {
		m->depth = 1;
		fh_monitor_leave(m);
	}
}

/* The caller owns the monitor. Threads that waited before a fork() are gone. */
static zend_always_inline void fh_monitor_adopt(fh_monitor *m) {
	if (UNEXPECTED(m->forks != fh_forks)) {
		m->forks = fh_forks;
		m->head = m->tail = NULL;
		atomic_store_explicit(&m->waiters, 0, memory_order_relaxed);
	}
}

/* Sleeps until the thread is notified and may have the lock (then it is parked), or
 * until the time is over or it is killed. */
static void fh_monitor_sleep(fh_monitor *m, fh_waiter *self, uint64_t deadline) {
	fh_cond_init(&self->cond);
	fh_thread_set_waiting(m, &self->cond);
	fh_monitor_lot *lot = fh_lot_lock(m);
	self->asleep = true;
	while (self->parked ? self->wake == FH_ASLEEP
			: !atomic_load_explicit(&self->signaled, memory_order_relaxed) && !fh_thread_killed()) {
		if (fh_cond_wait_until(&self->cond, &lot->mutex, self->parked ? 0 : deadline) == ETIMEDOUT && !self->parked) {
			break;
		}
	}
	self->asleep = false;
	pthread_mutex_unlock(&lot->mutex);
	fh_thread_set_waiting(NULL, NULL);
	/* Whoever signals holds the lot or, in kill(), what set_waiting() locks. */
	pthread_cond_destroy(&self->cond);
}

bool fh_monitor_wait(fh_monitor *m, zend_long timeout) {
	uint64_t deadline = fh_deadline(timeout);
	fh_waiter self = { .next = NULL, .parked = false, .asleep = false };

	fh_monitor_enter(m);
	fh_monitor_adopt(m);
	if (m->tail) {
		m->tail->next = &self;
	} else {
		m->head = &self;
	}
	m->tail = &self;
	atomic_fetch_add_explicit(&m->waiters, 1, memory_order_relaxed);

	uint32_t depth = m->depth;
	m->depth = 0;
	fh_monitor_release(m);

	bool signaled = false;
	uint32_t rounds = fh_spin_begin(&m->wait_score);
	for (uint32_t i = 0; i < rounds && !signaled; i++) {
		fh_spin_pause(i);
		signaled = atomic_load_explicit(&self.signaled, memory_order_relaxed);
	}
	if (rounds) {
		fh_spin_end(&m->wait_score, signaled);
	}
	if (!signaled) {
		fh_monitor_sleep(m, &self, deadline);
	}

	if (!self.parked) {
		fh_monitor_acquire(m);
	} else if (self.wake == FH_RETRY) {
		fh_monitor_acquire_slow(m, true);
	}
	atomic_store_explicit(&m->owner, fh_self(), memory_order_relaxed);
	m->depth = depth;

	/* Set by a previous owner, so having the lock is enough. */
	signaled = atomic_load_explicit(&self.signaled, memory_order_relaxed);
	if (!signaled) {
		fh_waiter *prev = NULL;
		for (fh_waiter *w = m->head; w != &self; w = w->next) {
			prev = w;
		}
		if (prev) {
			prev->next = self.next;
		} else {
			m->head = self.next;
		}
		if (m->tail == &self) {
			m->tail = prev;
		}
		atomic_fetch_sub_explicit(&m->waiters, 1, memory_order_relaxed);
	}
	fh_monitor_leave(m);
	if (!signaled) {
		fh_thread_check_kill();
	}
	return signaled;
}

void fh_monitor_notify(fh_monitor *m, bool all) {
	fh_monitor_enter(m);
	fh_monitor_adopt(m);
	if (m->head) {
		fh_monitor_lot *lot = fh_lot_lock(m);
		do {
			fh_waiter *w = m->head;
			m->head = w->next;
			if (!m->head) {
				m->tail = NULL;
			}
			atomic_fetch_sub_explicit(&m->waiters, 1, memory_order_relaxed);
			if (w->asleep) {
				/* We own the monitor, so releasing it will find the bit. */
				if (!(atomic_fetch_or_explicit(&m->word, FH_PARKED, memory_order_relaxed) & FH_PARKED)) {
					m->fair_at = fh_now_us() + FH_FAIR_US;
				}
				fh_park_add(lot, m, w, false);
			}
			/* A thread that is not asleep looks at this before it goes to sleep. It
			 * cannot return, and w cannot vanish, before we release the monitor. */
			atomic_store_explicit(&w->signaled, true, memory_order_relaxed);
		} while (all && m->head);
		pthread_mutex_unlock(&lot->mutex);
	}
	fh_monitor_leave(m);
}

bool fh_monitor_has_waiters(fh_monitor *m) {
	return atomic_load_explicit(&m->waiters, memory_order_relaxed) != 0;
}

/* Wakes a thread that was killed: it checks the flag with the lot locked before it
 * sleeps. The caller may hold the mutex of the thread, nobody takes the two in the
 * other order. */
bool fh_monitor_try_wake(fh_monitor *m, pthread_cond_t *cond) {
	fh_monitor_lot *lot = fh_lot_lock(m);
	pthread_cond_broadcast(cond);
	pthread_mutex_unlock(&lot->mutex);
	return true;
}

/* {{{ threads that wait for something else than the monitor
 *
 * They use its lot, because that is where kill() looks for them. */
void fh_sleeper_init(fh_sleeper *w) {
	w->next = NULL;
	w->awake = false;
	fh_cond_init(&w->cond);
}

void fh_sleeper_destroy(fh_sleeper *w) {
	pthread_cond_destroy(&w->cond);
}

bool fh_sleep(fh_monitor *m, fh_sleeper *w, uint64_t deadline, bool certain) {
	if (!certain) {
		fh_thread_set_waiting(m, &w->cond);
	}
	fh_monitor_lot *lot = fh_lot_lock(m);
	while (!w->awake && (certain || !fh_thread_killed())) {
		if (fh_cond_wait_until(&w->cond, &lot->mutex, deadline) == ETIMEDOUT) {
			break;
		}
	}
	bool awake = w->awake;
	pthread_mutex_unlock(&lot->mutex);
	if (!certain) {
		fh_thread_set_waiting(NULL, NULL);
		if (!awake) {
			fh_thread_check_kill();
		}
	}
	return awake;
}

void fh_wake(fh_monitor *m, fh_sleeper *w) {
	fh_monitor_lot *lot = fh_lot_lock(m);
	w->awake = true;
	pthread_cond_signal(&w->cond);
	pthread_mutex_unlock(&lot->mutex);
}
/* }}} */

static void fh_monitors_fork(fh_fork_phase phase) {
	for (int i = 0; i < FH_MONITOR_LOTS; i++) {
		fh_monitor_lot *lot = &fh_monitor_lots[i];
		if (phase == FH_FORK_PREPARE) {
			pthread_mutex_lock(&lot->mutex);
		} else if (phase == FH_FORK_PARENT) {
			pthread_mutex_unlock(&lot->mutex);
		} else {
			/* Threads that do not exist here may have been waiting for the mutex. */
			pthread_mutex_unlock(&lot->mutex);
			pthread_mutex_init(&lot->mutex, NULL);
			lot->head = lot->tail = NULL;
		}
	}
	fh_forks += phase == FH_FORK_CHILD;
}
/* }}} */

/* {{{ Mutex and Cond handles
 *
 * A handle is (generation << 32 | slot + 1). Slots live in chunks that are never
 * moved or freed before MSHUTDOWN, so looking one up needs no lock and a stale
 * or invented handle is detected instead of dereferenced.
 *
 * A slot may be destroyed and reused right after somebody has looked it up.
 * Therefore its mutex or condition stays initialised and it is only ever reused
 * for the same kind; the handle is checked again once the mutex is held. */
#define FH_HANDLE_CHUNK      256
#define FH_HANDLE_MAX_CHUNKS 65536

typedef struct {
	_Atomic uint32_t generation; /* odd while in use */
	atomic_uint waiting;         /* threads in fh_handle_wait() */
	uint8_t kind;                /* never changes */
	uint32_t next_free;
	union {
		pthread_mutex_t mutex;
		pthread_cond_t cond;
	} u;
} fh_handle_slot;

static _Atomic(fh_handle_slot *) fh_handle_chunks[FH_HANDLE_MAX_CHUNKS];
static pthread_mutex_t fh_handle_table_lock = PTHREAD_MUTEX_INITIALIZER;
static uint32_t fh_handle_count, fh_handle_free_list[FH_HANDLE_COND + 1]; /* slot + 1 */

static fh_handle_slot *fh_handle_slot_at(uint32_t index) {
	if (index / FH_HANDLE_CHUNK >= FH_HANDLE_MAX_CHUNKS) {
		return NULL;
	}
	fh_handle_slot *chunk = atomic_load_explicit(&fh_handle_chunks[index / FH_HANDLE_CHUNK], memory_order_acquire);
	return chunk ? &chunk[index % FH_HANDLE_CHUNK] : NULL;
}

zend_long fh_handle_create(fh_handle_kind kind) {
	fh_handle_slot *slot = NULL;
	uint32_t index = 0, generation = 0;

	pthread_mutex_lock(&fh_handle_table_lock);
	if (fh_handle_free_list[kind]) {
		index = fh_handle_free_list[kind] - 1;
		slot = fh_handle_slot_at(index);
		fh_handle_free_list[kind] = slot->next_free;
	} else if (fh_handle_count < FH_HANDLE_CHUNK * FH_HANDLE_MAX_CHUNKS) {
		index = fh_handle_count;
		if (index % FH_HANDLE_CHUNK == 0) {
			fh_handle_slot *chunk = calloc(FH_HANDLE_CHUNK, sizeof(*chunk));
			if (!chunk) {
				pthread_mutex_unlock(&fh_handle_table_lock);
				return 0;
			}
			atomic_store_explicit(&fh_handle_chunks[index / FH_HANDLE_CHUNK], chunk, memory_order_release);
		}
		fh_handle_count++;
		slot = fh_handle_slot_at(index);
		slot->kind = (uint8_t) kind;
		if (kind == FH_HANDLE_MUTEX) {
			pthread_mutexattr_t attr;
			pthread_mutexattr_init(&attr);
			pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_ERRORCHECK);
			pthread_mutex_init(&slot->u.mutex, &attr);
			pthread_mutexattr_destroy(&attr);
		} else {
			fh_cond_init(&slot->u.cond);
		}
	}
	if (slot) {
		generation = atomic_fetch_add(&slot->generation, 1) + 1;
	}
	pthread_mutex_unlock(&fh_handle_table_lock);
	return slot ? (zend_long) (((uint64_t) (generation & 0x7fffffff) << 32) | (index + 1)) : 0;
}

static fh_handle_slot *fh_handle_lookup(zend_long handle, fh_handle_kind kind) {
	uint32_t index = (uint32_t) handle;
	uint32_t generation = (uint32_t) ((uint64_t) handle >> 32);

	if (handle <= 0 || index == 0 || !(generation & 1)) {
		return NULL;
	}
	fh_handle_slot *slot = fh_handle_slot_at(index - 1);
	if (!slot
	 || (atomic_load(&slot->generation) & 0x7fffffff) != generation
	 || slot->kind != kind) {
		return NULL;
	}
	return slot;
}

bool fh_handle_is_valid(zend_long handle, fh_handle_kind kind) {
	return fh_handle_lookup(handle, kind) != NULL;
}

/* The mutex is held: is it still the one the handle stands for? */
static int fh_handle_locked(fh_handle_slot *slot, zend_long mutex) {
	if (EXPECTED(fh_handle_is_valid(mutex, FH_HANDLE_MUTEX))) {
		return 0;
	}
	pthread_mutex_unlock(&slot->u.mutex);
	return EINVAL;
}

int fh_handle_lock(zend_long mutex, bool try) {
	fh_handle_slot *slot = fh_handle_lookup(mutex, FH_HANDLE_MUTEX);
	if (!slot) {
		return EINVAL;
	}
	int rc = try ? pthread_mutex_trylock(&slot->u.mutex) : pthread_mutex_lock(&slot->u.mutex);
	return rc ? rc : fh_handle_locked(slot, mutex);
}

int fh_handle_unlock(zend_long mutex) {
	/* Nobody can destroy a mutex we have locked. */
	fh_handle_slot *slot = fh_handle_lookup(mutex, FH_HANDLE_MUTEX);
	return slot ? pthread_mutex_unlock(&slot->u.mutex) : EINVAL;
}

int fh_handle_signal(zend_long cond, bool all) {
	/* At worst this wakes a waiter of the condition's successor for no reason. */
	fh_handle_slot *slot = fh_handle_lookup(cond, FH_HANDLE_COND);
	if (!slot) {
		return EINVAL;
	}
	return all ? pthread_cond_broadcast(&slot->u.cond) : pthread_cond_signal(&slot->u.cond);
}

int fh_handle_wait(zend_long cond, zend_long mutex, zend_long timeout) {
	fh_handle_slot *c = fh_handle_lookup(cond, FH_HANDLE_COND);
	fh_handle_slot *m = fh_handle_lookup(mutex, FH_HANDLE_MUTEX);
	if (!c || !m) {
		return EINVAL;
	}
	/* See fh_handle_destroy(): one of us notices the other. */
	atomic_fetch_add(&c->waiting, 1);
	int rc = EINVAL;
	if (fh_handle_is_valid(cond, FH_HANDLE_COND)) {
		/* kill() wakes everybody who waits here, which POSIX allows. */
		fh_thread_set_waiting(NULL, &c->u.cond);
		rc = fh_thread_killed() ? 0 : fh_cond_wait(&c->u.cond, &m->u.mutex, timeout);
		fh_thread_set_waiting(NULL, NULL);
		if (rc == 0 || rc == ETIMEDOUT) {
			int locked = fh_handle_locked(m, mutex);
			rc = locked ? locked : rc;
		}
	}
	atomic_fetch_sub(&c->waiting, 1);
	return rc;
}

int fh_handle_destroy(zend_long handle, fh_handle_kind kind) {
	int rc = 0;
	pthread_mutex_lock(&fh_handle_table_lock);
	fh_handle_slot *slot = fh_handle_lookup(handle, kind);
	if (!slot) {
		rc = EINVAL;
	} else if (kind == FH_HANDLE_MUTEX) {
		if (pthread_mutex_trylock(&slot->u.mutex) != 0) {
			rc = EBUSY;
		} else {
			atomic_fetch_add(&slot->generation, 1);
			pthread_mutex_unlock(&slot->u.mutex);
		}
	} else {
		atomic_fetch_add(&slot->generation, 1);
		if (atomic_load(&slot->waiting)) {
			atomic_fetch_sub(&slot->generation, 1);
			rc = EBUSY;
		}
	}
	if (!rc) {
		slot->next_free = fh_handle_free_list[kind];
		fh_handle_free_list[kind] = (uint32_t) handle;
	}
	pthread_mutex_unlock(&fh_handle_table_lock);
	return rc;
}

void fh_handles_fork(fh_fork_phase phase) {
	fh_monitors_fork(phase);
	if (phase == FH_FORK_PREPARE) {
		pthread_mutex_lock(&fh_handle_table_lock);
	} else {
		pthread_mutex_unlock(&fh_handle_table_lock);
	}
}

void fh_handles_shutdown(void) {
	for (uint32_t i = 0; i < FH_HANDLE_MAX_CHUNKS; i++) {
		fh_handle_slot *chunk = atomic_load_explicit(&fh_handle_chunks[i], memory_order_relaxed);
		if (!chunk) {
			break;
		}
		free(chunk);
		atomic_store_explicit(&fh_handle_chunks[i], NULL, memory_order_relaxed);
	}
	fh_handle_count = 0;
	memset(fh_handle_free_list, 0, sizeof(fh_handle_free_list));
}
/* }}} */
