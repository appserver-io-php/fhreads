/*
 * Threads: a cache of parked OS threads with their TSRM context, the execution
 * of Thread::run() in a request of its own, and the worker loop.
 */
#include "../php_fhreads.h"
#include "SAPI.h"
#include "zend_strtod.h"
#include "php_main.h"
#include "php_output.h"
#include "ext/standard/basic_functions.h"
#include "zend_observer.h"
#include "zend_signal.h"
#include "zend_virtual_cwd.h"

#include <errno.h>
#ifdef __GLIBC__
# include <malloc.h>
#endif
#include <signal.h>
#include <unistd.h>

#define FH_STACK_SIZE (8 * 1024 * 1024)
/* Ignored by default, and almost nobody else uses it. Its only job is to make
 * blocking system calls of a killed thread return early. */
#define FH_KILL_SIGNAL SIGURG

/* {{{ types */
typedef struct _fh_task {
	struct _fh_task *next;
	fh_shared *object;
	bool keep; /* for collect(), see fh_worker_stack() */
	bool linked; /* still refers to its worker, see fh_worker_unlink() */
} fh_task;

typedef struct {
	fh_task *head, *tail;
	zend_long count;
} fh_task_list;

struct _fh_thread {
	atomic_uint refs;            /* the object, the running thread, its creator */
	pthread_mutex_t mutex;       /* guards everything below unless atomic */
	pthread_cond_t cond;         /* prepared, new task, shutdown, kill, finished */
	uint64_t creator;            /* context that created the object */
	zend_ulong creator_id;
	atomic_uint generation;      /* detects threads lost in a fork() */
	atomic_uintptr_t id;
	bool started, prepared, failed, finished, joined, detached, shutdown;
	bool released;               /* the running thread has dropped the object */
	atomic_bool idle, killed;

	pthread_t os_thread;         /* valid while interrupt is set */
	zend_atomic_bool *interrupt; /* EG(vm_interrupt) of the running thread */
	bool unwinding; /* kill() has ended its code, only used by itself */
	fh_monitor *waiting;         /* NULL in Cond::wait() */
	pthread_cond_t *waiting_cond;
	fh_thread *joining;          /* what the running thread waits for in join() */
	fh_thread *run_next, *run_prev; /* fh_running, guarded by its lock */

	fh_task_list queue;              /* tasks of a worker */
	fh_task_list done;               /* finished, waiting for collect() */

	/* Counts what cond reports, see fh_thread_await(). Who looks at it all the time
	 * must not take the cache line of the mutex away. */
	char pad[128];
	atomic_uint events;

	/* The worker takes over all waiting tasks at once. As long as it has some, it does
	 * not get into the way of stack(). Locked after the mutex if both are needed. */
	char pad2[128];
	fh_lock taken_lock;
	fh_task_list taken;
	atomic_bool collects;        /* collect() was called at least once */
};

typedef struct _fh_child {
	struct _fh_child *next;
	fh_thread *thread;
} fh_child;

/* Lives on the stack of start(), which waits until the thread is prepared. */
typedef struct {
	fh_shared *object;
	fh_thread *thread;
	fh_source *source;
	zend_long options;
	void *server_context;
	int argc;
	char **argv;
	char *path_translated;
	char cwd[MAXPATHLEN];
} fh_job;

typedef struct _fh_os_thread {
	struct _fh_os_thread *next;
	struct _fh_os_thread *known_next, **known_link; /* fh_os_known */
	pthread_t id;
	pthread_cond_t cond;
	atomic_uint events; /* counts changes of the two below */
	fh_job *job;
	bool quit;
} fh_os_thread;
/* }}} */

/* {{{ waiting
 * To sleep and to be woken costs two system calls and 5 to 10 us, more than most of
 * what our threads wait for takes. So they look for a moment before they sleep, for
 * about as long as that would cost: at worst it doubles the price of a wait. */
#define FH_SPIN_US 20

static bool fh_may_spin; /* somebody else can make progress meanwhile */

static zend_always_inline void fh_relax(void) {
#if defined(__aarch64__)
	__asm__ __volatile__("isb");
#elif defined(__x86_64__)
	__builtin_ia32_pause();
#endif
}

/* True as soon as the counter differs from seen. Tells nothing about the data that
 * belongs to it: the caller looks at that with the lock held. */
static bool fh_spin(const atomic_uint *events, unsigned seen) {
	if (!fh_may_spin) {
		return false;
	}
	uint64_t end = fh_now_us() + FH_SPIN_US;
	/* Less and less often: every look takes the cache line away from the thread that
	 * is about to write to it. */
	for (int pause = 1;; pause += pause < 64 ? (pause + 7) / 8 : 0) {
		if (atomic_load_explicit(events, memory_order_relaxed) != seen) {
			return true;
		}
		for (int i = 0; i < pause; i++) {
			fh_relax();
		}
		if (pause >= 16 && fh_now_us() >= end) {
			break;
		}
	}
	return false;
}
/* }}} */

/* {{{ thread cache */
static pthread_mutex_t fh_cache_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t fh_cache_cond;
static fh_os_thread *fh_cache_idle;
static zend_long fh_cache_count, fh_os_threads;
static bool fh_cache_closed;
static zend_long fh_cache_trimming; /* parked as well, but not in the list, see fh_os_thread_trim() */
/* The thread that ended last; the next one to end joins it. Nobody may still be
 * executing our code when the module is unloaded. */
static pthread_t fh_cache_zombie;
static bool fh_cache_has_zombie;
static atomic_uint fh_generation = 1;
static pthread_mutex_t fh_running_lock = PTHREAD_MUTEX_INITIALIZER;
static fh_thread *fh_running;
/* This process was forked while other threads were running. */
static bool fh_threads_lost;
/* ... or it was forked by this thread of ours, which is its main thread now. */
static pthread_t fh_forked_by;
static bool fh_forked_by_thread;
static _Atomic uint64_t fh_contexts = 1;

static void fh_thread_execute(fh_job *job);

/* Held while PHP adds or removes a thread: TSRM has a lock of its own for that, which a
 * fork() at this moment would leave locked in the child for good. */
static pthread_mutex_t fh_tsrm_lock = PTHREAD_MUTEX_INITIALIZER;
static fh_os_thread *fh_os_known; /* threads that TSRM has data for, guarded by the lock */

/* A thread that is lost in the child of a fork() stays in the table of TSRM. The next
 * one with the same id, which is likely, would destroy its data as if it was its own:
 * extensions then free memory without a memory manager. An entry without an id is not
 * found anymore. The structure is private, so it is only touched if it looks as expected. */
static void fh_tsrm_forget(pthread_t id) {
	struct { void **storage; int count; pthread_t id; } *entry = ts_resource_ex(0, &id);
	if (entry && pthread_equal(entry->id, id)) {
		memset(&entry->id, 0, sizeof(entry->id));
	}
}

/*
 * free() of glibc only gives memory back from the end of a heap, and every thread may get
 * a heap of its own. What short threads leave behind is free, but stays with the process
 * for good. So a thread that is parked for a while without a new job returns it, once
 * after the last thread has ended. Holds fh_cache_lock, but not while it does that.
 */
#ifdef __GLIBC__
# define FH_TRIM_AFTER 1000000 /* microseconds */
static unsigned fh_ended, fh_trimmed; /* threads so far, guarded by fh_cache_lock */

static void fh_os_thread_trim(fh_os_thread *self) {
	while (!self->job && !self->quit) {
		if (fh_cond_wait(&self->cond, &fh_cache_lock, FH_TRIM_AFTER) == ETIMEDOUT) {
			break;
		}
	}
	if (self->job || self->quit || fh_trimmed == fh_ended) {
		return;
	}
	fh_trimmed = fh_ended;
	/* A job must not have to wait for this, so it is not in the list meanwhile. */
	fh_os_thread **link = &fh_cache_idle;
	while (*link != self) {
		link = &(*link)->next;
	}
	*link = self->next;
	fh_cache_count--;
	fh_cache_trimming++;
	pthread_mutex_unlock(&fh_cache_lock);
	malloc_trim(0);
	pthread_mutex_lock(&fh_cache_lock);
	fh_cache_trimming--;
	if (fh_cache_closed) {
		self->quit = true;
		return;
	}
	self->next = fh_cache_idle;
	fh_cache_idle = self;
	fh_cache_count++;
}
#endif

static void *fh_os_thread_main(void *arg) {
	fh_os_thread *self = arg;
	fh_job *job = self->job;

#if defined(__APPLE__)
	pthread_setname_np("fhreads");
#elif defined(__linux__)
	pthread_setname_np(pthread_self(), "fhreads");
#endif
	pthread_mutex_lock(&fh_tsrm_lock);
	ts_resource(0);
	self->id = pthread_self();
	self->known_next = fh_os_known;
	self->known_link = &fh_os_known;
	if (fh_os_known) {
		fh_os_known->known_link = &self->known_next;
	}
	fh_os_known = self;
	pthread_mutex_unlock(&fh_tsrm_lock);
	ZEND_TSRMLS_CACHE_UPDATE();
#ifdef ZEND_SIGNALS
	/* The handlers are those of the process. The main thread has installed them, and
	 * what it changed since must not be reset by every request of ours. */
	SIGG(reset) = 0;
#endif

	while (job) {
		zend_long limit = FHG(thread_cache);
		fh_thread_execute(job);
		if (UNEXPECTED(fh_forked_by_thread) && pthread_equal(fh_forked_by, pthread_self())) {
			/* The end of the script, and nobody else is there to end the process. */
			fflush(NULL);
			_exit(EG(exit_status));
		}

		pthread_mutex_lock(&fh_cache_lock);
		self->job = NULL;
#ifdef __GLIBC__
		fh_ended++;
#endif
		if (!fh_cache_closed && fh_cache_count < limit) {
			unsigned seen = atomic_load_explicit(&self->events, memory_order_relaxed);
			self->next = fh_cache_idle;
			fh_cache_idle = self;
			fh_cache_count++;
			pthread_mutex_unlock(&fh_cache_lock);
			fh_spin(&self->events, seen);
			pthread_mutex_lock(&fh_cache_lock);
#ifdef __GLIBC__
			fh_os_thread_trim(self);
#endif
			while (!self->job && !self->quit) {
				pthread_cond_wait(&self->cond, &fh_cache_lock);
			}
		}
		job = self->job;
		pthread_mutex_unlock(&fh_cache_lock);
	}

	zend_shutdown_strtod(); /* the engine only does this for the main thread */
	pthread_mutex_lock(&fh_tsrm_lock);
	*self->known_link = self->known_next;
	if (self->known_next) {
		self->known_next->known_link = self->known_link;
	}
	ts_free_thread();
	pthread_mutex_unlock(&fh_tsrm_lock);
	pthread_cond_destroy(&self->cond);
	free(self);

	pthread_mutex_lock(&fh_cache_lock);
	pthread_t zombie = fh_cache_zombie;
	bool has_zombie = fh_cache_has_zombie;
	fh_cache_zombie = pthread_self();
	fh_cache_has_zombie = true;
	pthread_mutex_unlock(&fh_cache_lock);
	if (has_zombie) {
		pthread_join(zombie, NULL);
	}

	pthread_mutex_lock(&fh_cache_lock);
	if (--fh_os_threads == 0) {
		pthread_cond_broadcast(&fh_cache_cond);
	}
	pthread_mutex_unlock(&fh_cache_lock);
	return NULL;
}

/* Both sides hold fh_cache_lock. */
static void fh_os_thread_wake(fh_os_thread *t) {
	atomic_fetch_add_explicit(&t->events, 1, memory_order_relaxed);
	pthread_cond_signal(&t->cond);
}

static int fh_os_thread_run(fh_job *job) {
	pthread_mutex_lock(&fh_cache_lock);
	fh_os_thread *t = fh_cache_idle;
	if (t) {
		fh_cache_idle = t->next;
		fh_cache_count--;
		t->job = job;
		fh_os_thread_wake(t);
		pthread_mutex_unlock(&fh_cache_lock);
		return 0;
	}
	fh_os_threads++;
	pthread_mutex_unlock(&fh_cache_lock);

	t = pecalloc(1, sizeof(*t), 1);
	fh_cond_init(&t->cond);
	t->job = job;

	pthread_t id;
	pthread_attr_t attr;
	sigset_t all, old;
	pthread_attr_init(&attr);
	pthread_attr_setstacksize(&attr, FH_STACK_SIZE);
	/* Process signals belong to the main thread, where pcntl expects them. */
	sigfillset(&all);
	sigdelset(&all, FH_KILL_SIGNAL);
	sigdelset(&all, SIGSEGV);
	sigdelset(&all, SIGBUS);
	sigdelset(&all, SIGFPE);
	sigdelset(&all, SIGILL);
	sigdelset(&all, SIGABRT);
	sigdelset(&all, SIGTRAP);
	pthread_sigmask(SIG_SETMASK, &all, &old);
	int rc = pthread_create(&id, &attr, fh_os_thread_main, t);
	pthread_sigmask(SIG_SETMASK, &old, NULL);
	pthread_attr_destroy(&attr);

	if (rc != 0) {
		pthread_cond_destroy(&t->cond);
		free(t);
		pthread_mutex_lock(&fh_cache_lock);
		fh_os_threads--;
		pthread_mutex_unlock(&fh_cache_lock);
	}
	return rc;
}

static void fh_thread_reset(fh_thread *t) {
	pthread_mutex_init(&t->mutex, NULL);
	fh_lock_init(&t->taken_lock);
	fh_cond_init(&t->cond);
	t->interrupt = NULL;
	t->waiting = NULL;
	t->waiting_cond = NULL;
	t->joining = NULL;
	atomic_store_explicit(&t->generation, atomic_load(&fh_generation), memory_order_release);
}

/* The thread was created before a fork(), and we are in the child: if it was
 * running, it is gone, and its mutex may be locked forever. */
static zend_never_inline void fh_thread_adopt(fh_thread *t) {
	pthread_mutex_lock(&fh_running_lock);
	if (atomic_load(&t->generation) != atomic_load(&fh_generation)) {
		t->finished = t->released = t->started;
		fh_thread_reset(t);
	}
	pthread_mutex_unlock(&fh_running_lock);
}

static zend_always_inline void fh_thread_lock(fh_thread *t) {
	if (UNEXPECTED(atomic_load_explicit(&t->generation, memory_order_acquire)
			!= atomic_load_explicit(&fh_generation, memory_order_relaxed))) {
		fh_thread_adopt(t);
	}
	/* Held for some nanoseconds only, but a contended mutex goes to sleep at once. */
	for (int i = 0; fh_may_spin && i < 100; i++) {
		if (pthread_mutex_trylock(&t->mutex) == 0) {
			return;
		}
		fh_relax();
	}
	pthread_mutex_lock(&t->mutex);
}

/* Something that others wait for has changed; the mutex is held. */
static void fh_thread_notify(fh_thread *t) {
	atomic_fetch_add_explicit(&t->events, 1, memory_order_relaxed);
	pthread_cond_broadcast(&t->cond);
}

/* Waits until something changes. The mutex is held before and after. No event gets
 * lost: they are counted with the mutex held, so if the number is still the same
 * once we have it again, whatever comes next finds us in pthread_cond_wait(). */
static void fh_thread_await(fh_thread *t) {
	unsigned seen = atomic_load_explicit(&t->events, memory_order_relaxed);
	pthread_mutex_unlock(&t->mutex);
	if (fh_spin(&t->events, seen)) {
		for (int i = 0; i < 10; i++) {
			fh_relax(); /* whoever has counted still holds the mutex */
		}
	}
	fh_thread_lock(t);
	if (atomic_load_explicit(&t->events, memory_order_relaxed) == seen) {
		pthread_cond_wait(&t->cond, &t->mutex);
	}
}

/* Locks of single objects cannot be covered: what another thread was modifying at
 * the moment of the fork() stays locked in the child. */
static void fh_fork_prepare(void) {
	pthread_mutex_lock(&fh_tsrm_lock);
	pthread_mutex_lock(&fh_cache_lock);
	pthread_mutex_lock(&fh_running_lock);
	fh_handles_fork(FH_FORK_PREPARE);
	fh_copy_fork(FH_FORK_PREPARE);
	fh_value_fork(FH_FORK_PREPARE);
	fh_gc_fork(FH_FORK_PREPARE, false);
}

static void fh_fork_done(fh_fork_phase phase, bool threads_lost) {
	fh_gc_fork(phase, threads_lost);
	fh_value_fork(phase);
	fh_copy_fork(phase);
	fh_handles_fork(phase);
	pthread_mutex_unlock(&fh_running_lock);
	pthread_mutex_unlock(&fh_cache_lock);
	pthread_mutex_unlock(&fh_tsrm_lock);
}

static void fh_fork_parent(void) {
	fh_fork_done(FH_FORK_PARENT, false);
}

static void fh_fork_child(void) {
	/* Only the calling thread exists in the child. */
	fh_thread *self = FHG(current);
	bool lost = fh_os_threads - fh_cache_count - fh_cache_trimming > (self ? 1 : 0);

	fh_threads_lost |= lost || self;
	fh_cache_idle = NULL;
	fh_cache_count = fh_cache_trimming = 0;
	fh_os_threads = self ? 1 : 0;
	fh_cache_has_zombie = false;
	fh_cond_init(&fh_cache_cond);
	atomic_fetch_add(&fh_generation, 1);
	fh_running = self;
	if (self) {
		self->run_next = self->run_prev = NULL;
		fh_thread_reset(self);
		self->os_thread = pthread_self();
		self->interrupt = &EG(vm_interrupt);
		fh_forked_by = pthread_self();
		fh_forked_by_thread = true;
	}
	fh_os_thread *known = fh_os_known;
	fh_os_known = NULL;
	for (fh_os_thread *next; known; known = next) {
		next = known->known_next;
		if (pthread_equal(known->id, pthread_self())) {
			known->known_next = NULL;
			known->known_link = &fh_os_known;
			fh_os_known = known;
		} else {
			fh_tsrm_forget(known->id);
		}
	}
	fh_object_fork_child();
	fh_fork_done(FH_FORK_CHILD, lost || self);
}
/* }}} */

/* {{{ fh_thread */
fh_thread *fh_thread_new(void) {
	fh_thread *t = pecalloc(1, sizeof(*t), 1);
	atomic_init(&t->refs, 1);
	pthread_mutex_init(&t->mutex, NULL);
	fh_lock_init(&t->taken_lock);
	fh_cond_init(&t->cond);
	t->creator = FHG(context);
	t->creator_id = fh_self();
	atomic_init(&t->generation, atomic_load(&fh_generation));
	return t;
}

static void fh_tasks_clear(fh_task_list *q) {
	fh_task *task = q->head;
	q->head = q->tail = NULL;
	q->count = 0;
	while (task) {
		fh_task *next = task->next;
		fh_shared_release_slot(task->object);
		free(task);
		task = next;
	}
}

static void fh_tasks_push(fh_task_list *q, fh_task *task) {
	task->next = NULL;
	if (q->tail) {
		q->tail->next = task;
	} else {
		q->head = task;
	}
	q->tail = task;
	q->count++;
}

static fh_task *fh_tasks_pop(fh_task_list *q) {
	fh_task *task = q->head;
	if (task) {
		q->head = task->next;
		if (!q->head) {
			q->tail = NULL;
		}
		q->count--;
	}
	return task;
}

void fh_thread_free(fh_thread *t) {
	if (atomic_fetch_sub_explicit(&t->refs, 1, memory_order_acq_rel) != 1) {
		return;
	}
	fh_tasks_clear(&t->taken);
	fh_tasks_clear(&t->queue);
	fh_tasks_clear(&t->done);
	pthread_mutex_destroy(&t->mutex);
	pthread_cond_destroy(&t->cond);
	free(t);
}

#define FH_LOCKED(t, expr) \
	fh_thread_lock(t); \
	bool result = (expr); \
	pthread_mutex_unlock(&(t)->mutex); \
	return result

bool fh_thread_is_started(fh_thread *t) { FH_LOCKED(t, t->started); }
bool fh_thread_is_joined(fh_thread *t) { FH_LOCKED(t, t->joined); }
bool fh_thread_is_over(fh_thread *t) { FH_LOCKED(t, t->joined && t->finished); }
bool fh_thread_is_shutdown(fh_thread *t) { FH_LOCKED(t, t->shutdown); }
bool fh_thread_is_working(fh_thread *t) { FH_LOCKED(t, t->started && !t->finished && !atomic_load(&t->idle)); }
zend_ulong fh_thread_id(fh_thread *t) { return atomic_load(&t->id); }
zend_ulong fh_thread_creator_id(fh_thread *t) { return t->creator_id; }
fh_shared *fh_thread_current(void) { return FHG(current_object); }

bool fh_thread_killed(void) {
	fh_thread *t = FHG(current);
	return t && atomic_load_explicit(&t->killed, memory_order_acquire);
}

/* kill() may have ended a wait before it could interrupt the engine. No PHP code
 * shall see the result, except what runs while the thread unwinds. */
void fh_thread_check_kill(void) {
	if (fh_thread_killed() && !FHG(current)->unwinding) {
		zend_atomic_bool_store(&EG(vm_interrupt), true);
	}
}

void fh_thread_set_waiting(fh_monitor *m, pthread_cond_t *cond) {
	fh_thread *t = FHG(current);
	if (t) {
		fh_thread_lock(t);
		t->waiting = m;
		t->waiting_cond = cond;
		pthread_mutex_unlock(&t->mutex);
	}
}

/* {{{ kill
 *
 * The signal and the wake-up may come a moment too early: before the thread enters
 * a system call, or while somebody else holds the monitor it waits on. So whoever
 * joins a killed thread repeats them. */
static void fh_thread_kill_ex(fh_thread *t);

/* Returns false if it has to be repeated. */
static bool fh_thread_interrupt(fh_thread *t) {
	bool done = true;
	fh_thread *child = NULL;

	fh_thread_lock(t);
	if (t->started && !t->finished) {
		if (t->interrupt) {
			zend_atomic_bool_store(t->interrupt, true);
			pthread_kill(t->os_thread, FH_KILL_SIGNAL);
			if (t->waiting) {
				done = fh_monitor_try_wake(t->waiting, t->waiting_cond);
			} else if (t->waiting_cond) {
				pthread_cond_broadcast(t->waiting_cond);
			}
		}
		if (t->joining) {
			child = t->joining;
			atomic_fetch_add_explicit(&child->refs, 1, memory_order_relaxed);
		}
	}
	fh_thread_notify(t);
	pthread_mutex_unlock(&t->mutex);

	if (child) {
		/* It cannot end before the thread it is waiting for. */
		fh_thread_kill_ex(child);
		fh_thread_free(child);
	}
	return done;
}

static void fh_thread_kill_ex(fh_thread *t) {
	atomic_store_explicit(&t->killed, true, memory_order_release);
	/* Monitors are usually held for a very short time. Do not insist: their owner
	 * may be waiting for something the caller has locked. */
	for (int i = 0; !fh_thread_interrupt(t) && i < 200; i++) {
		if (i < 100) {
			sched_yield();
		} else {
			usleep(1000);
		}
	}
}

static void fh_thread_set_joining(fh_thread *t) {
	fh_thread *self = FHG(current);
	if (self) {
		fh_thread_lock(self);
		self->joining = t;
		pthread_mutex_unlock(&self->mutex);
	}
}

/* The caller holds a reference to t. */
static void fh_thread_wait_finished(fh_thread *t) {
	fh_thread_set_joining(t);
	if (fh_thread_killed()) {
		fh_thread_kill_ex(t);
	}
	fh_thread_lock(t);
	while (!t->finished) {
		if (!atomic_load(&t->killed)) {
			fh_thread_await(t);
		} else if (fh_cond_wait(&t->cond, &t->mutex, 10000) == ETIMEDOUT && !t->finished) {
			pthread_mutex_unlock(&t->mutex);
			fh_thread_interrupt(t);
			fh_thread_lock(t);
		}
	}
	pthread_mutex_unlock(&t->mutex);
	fh_thread_set_joining(NULL);
}
/* }}} */

/* Marks the thread as joined; false if there is nothing to wait for. */
static bool fh_thread_begin_join(fh_thread *t) {
	fh_thread_lock(t);
	bool join = t->started && !t->joined && !t->detached;
	if (join) {
		t->joined = true;
		t->shutdown = true;
		fh_thread_notify(t);
	}
	pthread_mutex_unlock(&t->mutex);
	return join;
}

fh_join_result fh_thread_join(fh_shared *s) {
	fh_thread *t = s->thread;
	if (t->creator != FHG(context) || t == FHG(current)) {
		return FH_JOIN_CONTEXT;
	}
	if (!fh_thread_begin_join(t)) {
		return FH_JOIN_NOT_JOINABLE;
	}
	fh_thread_wait_finished(t);
	return FH_JOIN_OK;
}

bool fh_thread_detach(fh_shared *s) {
	fh_thread *t = s->thread;
	fh_thread_lock(t);
	bool detach = t->started && !t->joined && !t->detached;
	if (detach) {
		t->detached = true;
	}
	pthread_mutex_unlock(&t->mutex);
	return detach;
}

bool fh_thread_kill(fh_shared *s) {
	fh_thread *t = s->thread;
	fh_thread_lock(t);
	bool running = t->started && !t->finished;
	pthread_mutex_unlock(&t->mutex);
	fh_thread_kill_ex(t);
	return running;
}

/* v2 joined a thread when its creator dropped it. We do the same unless the
 * object is still reachable otherwise, since somebody may join it later. */
void fh_thread_handle_dtor(fh_object *o) {
	fh_shared *s = o->shared;
	fh_thread *t = s->thread;
	if (o->context != FHG(context) || t->creator != FHG(context)) {
		return;
	}
	fh_thread_lock(t);
	/* one for this handle, two for the running thread: its pin and its $this */
	uint32_t own = t->released ? 1 : 3;
	bool abandoned = t->started && !t->joined && !t->detached
		&& atomic_load_explicit(&s->refs, memory_order_relaxed) <= own;
	pthread_mutex_unlock(&t->mutex);
	if (abandoned) {
		fh_thread_join(s);
	}
}
/* }}} */

/* {{{ termination info */
void fh_error_free(fh_error *error) {
	free(error->scope);
	free(error->function);
	free(error->file);
	free(error->message);
	free(error);
}

static char *fh_strdup_c(const char *s) {
	return s ? strdup(s) : NULL;
}

fh_error *fh_error_get(fh_shared *s) {
	fh_error *copy = NULL;
	fh_lock_acquire(&s->lock);
	if (s->error) {
		copy = pecalloc(1, sizeof(*copy), 1);
		copy->scope = fh_strdup_c(s->error->scope);
		copy->function = fh_strdup_c(s->error->function);
		copy->file = fh_strdup_c(s->error->file);
		copy->message = fh_strdup_c(s->error->message);
		copy->line = s->error->line;
	}
	fh_lock_release(&s->lock);
	return copy;
}

/* A task that is executed once more starts afresh. */
static void fh_error_clear(fh_shared *s) {
	fh_lock_acquire(&s->lock);
	fh_error *error = s->error;
	s->error = NULL;
	fh_lock_release(&s->lock);
	if (error) {
		fh_error_free(error);
	}
}

static char *fh_strdup(zend_string *s) {
	return s && ZSTR_LEN(s) ? strdup(ZSTR_VAL(s)) : NULL;
}

static void fh_error_record(zend_string *scope, zend_string *function, zend_string *file, zend_long line, zend_string *message) {
	fh_shared *s = FHG(task);
	fh_error *error = pecalloc(1, sizeof(*error), 1);
	error->scope = fh_strdup(scope);
	error->function = fh_strdup(function);
	error->file = fh_strdup(file);
	error->message = fh_strdup(message);
	error->line = line;
	/* The first error is the reason, others may follow from it. */
	fh_lock_acquire(&s->lock);
	bool first = !s->error;
	if (first) {
		s->error = error;
	}
	fh_lock_release(&s->lock);
	if (first) {
		atomic_fetch_or(&s->state, FH_ST_ERROR);
	} else {
		fh_error_free(error);
	}
}

static void fh_error_record_here(zend_string *file, zend_long line, zend_string *message) {
	zend_execute_data *ex = EG(current_execute_data);
	while (ex && (!ex->func || !ZEND_USER_CODE(ex->func->type))) {
		ex = ex->prev_execute_data;
	}
	zend_function *func = ex ? ex->func : NULL;
	if (func && !file) {
		file = func->op_array.filename;
		line = ex->opline->lineno;
	}
	fh_error_record(func && func->common.scope ? func->common.scope->name : NULL,
		func ? func->common.function_name : NULL, file, line, message);
}

static void fh_error_observer(int type, zend_string *file, uint32_t line, zend_string *message) {
	if (!FHG(task) || !(type & (E_ERROR | E_CORE_ERROR | E_COMPILE_ERROR | E_USER_ERROR | E_RECOVERABLE_ERROR | E_PARSE)) || (type & E_DONT_BAIL)) {
		return;
	}
	fh_error_record_here(file, line, message);
}

/* Takes the location of an uncaught exception from its first trace frame. */
static void fh_error_from_exception(zend_object *ex) {
	zval rv[4], *trace, *frame;
	zend_class_entry *base = instanceof_function(ex->ce, zend_ce_exception) ? zend_ce_exception : zend_ce_error;
	zend_string *scope = NULL, *function = NULL;

	if (!instanceof_function(ex->ce, base)) {
		return;
	}
	trace = zend_read_property(base, ex, ZEND_STRL("trace"), 1, &rv[0]);
	if (Z_TYPE_P(trace) == IS_ARRAY && (frame = zend_hash_index_find(Z_ARRVAL_P(trace), 0)) && Z_TYPE_P(frame) == IS_ARRAY) {
		zval *item = zend_hash_find(Z_ARRVAL_P(frame), ZSTR_KNOWN(ZEND_STR_CLASS));
		scope = item && Z_TYPE_P(item) == IS_STRING ? Z_STR_P(item) : NULL;
		item = zend_hash_find(Z_ARRVAL_P(frame), ZSTR_KNOWN(ZEND_STR_FUNCTION));
		function = item && Z_TYPE_P(item) == IS_STRING ? Z_STR_P(item) : NULL;
	}
	zval *message = zend_read_property(base, ex, ZEND_STRL("message"), 1, &rv[1]);
	zval *file = zend_read_property(base, ex, ZEND_STRL("file"), 1, &rv[2]);
	zval *line = zend_read_property(base, ex, ZEND_STRL("line"), 1, &rv[3]);
	fh_error_record(scope, function, Z_TYPE_P(file) == IS_STRING ? Z_STR_P(file) : NULL,
		Z_TYPE_P(line) == IS_LONG ? Z_LVAL_P(line) : 0, Z_TYPE_P(message) == IS_STRING ? Z_STR_P(message) : NULL);
}
/* }}} */

/* {{{ execution */
static void (*fh_previous_interrupt)(zend_execute_data *execute_data);

static void fh_interrupt(zend_execute_data *execute_data) {
	if (UNEXPECTED(fh_thread_killed()) && FHG(task) && !EG(exception)) {
		if (execute_data && execute_data->func && ZEND_USER_CODE(execute_data->func->type)) {
			const zend_op *op = execute_data->opline;
			if (((op->op1_type | op->op2_type) & (IS_TMP_VAR | IS_VAR))
			 && op->opcode != ZEND_FE_FETCH_R && op->opcode != ZEND_FE_FETCH_RW
			 && op->opcode != ZEND_FAST_RET) {
				/* This instruction is about to consume a temporary. The engine
				 * would consider it done and leak it, so wait for the next one. FAST_RET
				 * looks for interrupts before it does anything, and would do so forever. */
				zend_atomic_bool_store(&EG(vm_interrupt), true);
				return;
			}
		}
		FHG(current)->unwinding = true;
		fh_error_record_here(NULL, 0, NULL);
		zend_throw_unwind_exit();
		return;
	}
	if (fh_previous_interrupt) {
		fh_previous_interrupt(execute_data);
	}
}

static void fh_kill_handler(int signo) {
	(void) signo;
}

/* Reports what run() left behind. */
static void fh_handle_exception(void) {
	if (!EG(exception)) {
		return;
	}
	if (zend_is_unwind_exit(EG(exception)) || zend_is_graceful_exit(EG(exception))) {
		zend_clear_exception();
		return;
	}
	if (Z_TYPE(EG(user_exception_handler)) != IS_UNDEF) {
		zend_user_exception_handler();
		if (!EG(exception)) {
			return;
		}
	}
	if (zend_is_unwind_exit(EG(exception)) || zend_is_graceful_exit(EG(exception))) {
		zend_clear_exception();
		return;
	}
	fh_error_from_exception(EG(exception));
	zend_exception_error(EG(exception), E_ERROR);
}

void fh_call_bound(zval *closure, zend_object *obj, zval *return_value, HashTable *args) {
	const zend_function *func = zend_get_closure_method_def(Z_OBJ_P(closure));
	zval bound;
	zend_create_closure(&bound, (zend_function *) func, obj->ce, obj->ce, obj);
	zend_call_known_function((zend_function *) zend_get_closure_method_def(Z_OBJ(bound)), obj, obj->ce, return_value, 0, NULL, args);
	zval_ptr_dtor(&bound);
}

bool fh_call_from(fh_shared *s, zend_object *obj, zval *return_value) {
	zval closure;
	if (Z_ISUNDEF(s->run)) {
		return false;
	}
	if (fh_value_load(&closure, &s->run)) {
		fh_call_bound(&closure, obj, return_value, NULL);
	}
	zval_ptr_dtor(&closure);
	return true;
}

/* The frame that "calls" run(). Its presence makes the engine hand exceptions
 * back to us instead of reporting them on its own. */
static zend_internal_function fh_caller = { .type = ZEND_INTERNAL_FUNCTION };

/* Runs an object's run() method; never lets a bailout or exception escape. */
static void fh_run(fh_shared *s, zend_object *obj) {
	zend_function *run = zend_hash_str_find_ptr(&obj->ce->function_table, ZEND_STRL("run"));
	zend_execute_data frame, *previous = EG(current_execute_data);

	FHG(task) = s;
	atomic_fetch_or(&s->state, FH_ST_RUNNING);
	if (!Z_ISUNDEF(s->run) || (run && run->type == ZEND_USER_FUNCTION && !(run->common.fn_flags & ZEND_ACC_ABSTRACT))) {
		memset(&frame, 0, sizeof(frame));
		frame.func = (zend_function *) &fh_caller;
		zend_try {
			zval result;
			EG(current_execute_data) = &frame;
			ZVAL_UNDEF(&result);
			if (!fh_call_from(s, obj, &result)) {
				zend_call_known_function(run, obj, obj->ce, &result, 0, NULL, NULL);
			}
			zval_ptr_dtor(&result);
			fh_handle_exception();
		} zend_catch {
			atomic_fetch_or(&s->state, FH_ST_ERROR);
			if (EG(exception)) {
				zend_clear_exception();
			}
			fh_release_recover();
		} zend_end_try();
		EG(current_execute_data) = previous;
	}
	atomic_fetch_and(&s->state, ~FH_ST_RUNNING);
	FHG(task) = NULL;
}

static zend_string *fh_worker_name; /* "worker", permanent: no copy for every task */

/* Returns whether the task still refers to its worker. */
static bool fh_run_task(zend_object *worker_obj, fh_shared *s) {
	volatile bool linked = false;
	zval value;
	fh_key key = {0};

	atomic_fetch_and(&s->state, ~(FH_ST_DONE | FH_ST_ERROR));
	fh_error_clear(s);
	zend_try {
		zend_object *obj = fh_shared_handle(s);
		if (obj) {
			/* Tasks reach their worker through $this->worker. */
			bool sealed = obj->handlers == &fh_sealed_handlers;
			key.str = fh_worker_name;
			ZVAL_OBJ(&value, worker_obj);
			if (!sealed) {
				fh_store_write(fh_from_obj(obj), &key, &value, false);
				linked = true;
			}
			fh_run(s, obj);
			if (linked && atomic_load(&s->refs) <= 2) {
				/* Only the worker's list will know the task: avoid a cycle. */
				fh_store_delete(fh_from_obj(obj), &key);
				linked = false;
			}
			OBJ_RELEASE(obj);
		}
		if (EG(exception)) {
			FHG(task) = s;
			fh_handle_exception();
			FHG(task) = NULL;
		}
	} zend_catch {
		FHG(task) = NULL;
		fh_release_recover();
	} zend_end_try();
	atomic_fetch_or(&s->state, FH_ST_DONE);
	return linked;
}

/* Whoever has stacked a task may let go of it only after it has run. Then the worker
 * and its finished task would keep each other alive. */
static void fh_worker_unlink(fh_thread *t) {
	fh_key key = { .str = fh_worker_name };

	fh_thread_lock(t);
	for (zend_long rest = t->done.count; rest > 0 && t->done.head; rest--) {
		fh_task *task = fh_tasks_pop(&t->done);
		if (task->linked && atomic_load(&task->object->refs) == 1) {
			pthread_mutex_unlock(&t->mutex);
			task->linked = false;
			zend_object *obj = fh_shared_handle(task->object);
			if (obj) {
				fh_store_delete(fh_from_obj(obj), &key);
				OBJ_RELEASE(obj);
			}
			fh_thread_lock(t);
		}
		fh_tasks_push(&t->done, task);
	}
	pthread_mutex_unlock(&t->mutex);
}

/* The next task, or NULL if the worker is to end. After a kill() the remaining tasks
 * stay where they are and are released together with the worker. */
static fh_task *fh_worker_next(fh_thread *t) {
	while (!atomic_load(&t->killed)) {
		fh_lock_acquire(&t->taken_lock);
		fh_task *task = fh_tasks_pop(&t->taken);
		fh_lock_release(&t->taken_lock);
		if (task) {
			return task;
		}

		fh_thread_lock(t);
		while (!t->queue.head && !t->shutdown && !atomic_load(&t->killed)) {
			atomic_store(&t->idle, true);
			fh_thread_await(t);
			atomic_store(&t->idle, false);
		}
		bool over = !t->queue.head;
		fh_lock_acquire(&t->taken_lock);
		t->taken = t->queue;
		fh_lock_release(&t->taken_lock);
		memset(&t->queue, 0, sizeof(t->queue));
		pthread_mutex_unlock(&t->mutex);
		if (over) {
			break;
		}
	}
	return NULL;
}

static void fh_worker_loop(fh_thread *t, zend_object *worker_obj) {
	fh_task *task;
	while ((task = fh_worker_next(t))) {
		task->linked = fh_run_task(worker_obj, task->object);

		/* Without another reference collect() is the only way to the results. */
		if (task->keep || atomic_load_explicit(&t->collects, memory_order_relaxed) || !fh_shared_leave(task->object)) {
			fh_thread_lock(t);
			fh_tasks_push(&t->done, task);
			pthread_mutex_unlock(&t->mutex);
		} else {
			free(task);
		}
	}
	fh_worker_unlink(t);
}

/* One complete life of a thread. job is gone once t->prepared is set. */
static void fh_thread_execute(fh_job *job) {
	fh_thread *t = job->thread;
	fh_shared *s = job->object;
	zend_object *volatile obj = NULL;
	volatile bool prepared = false;

	SG(server_context) = job->server_context;
	SG(request_info).argc = job->argc;
	SG(request_info).argv = job->argv;
	SG(request_info).path_translated = job->path_translated;
	SG(sapi_started) = 0;
	PG(expose_php) = 0;
	PG(auto_globals_jit) = 1;
	FHG(current) = t;
	FHG(current_object) = s;

	pthread_mutex_lock(&fh_running_lock);
	t->run_prev = NULL;
	t->run_next = fh_running;
	if (fh_running) {
		fh_running->run_prev = t;
	}
	fh_running = t;
	pthread_mutex_unlock(&fh_running_lock);

	atomic_store(&t->id, fh_self());
	zend_update_current_locale(); /* the engine only does this for the main thread */
	if (php_request_startup() == SUCCESS) {
		PG(during_request_startup) = 0;
		zend_first_try {
			char cwd[MAXPATHLEN];
			if (job->cwd[0] && (!VCWD_GETCWD(cwd, sizeof(cwd)) || strcmp(cwd, job->cwd) != 0)) {
				if (VCWD_CHDIR(job->cwd) != 0) {
					/* the directory vanished; keep the default */
				}
			}
			fh_context_inherit(job->source);
			/* only now: session settings are locked once headers are sent */
			if (!(job->options & FH_ALLOW_HEADERS)) {
				SG(headers_sent) = 1;
				SG(request_info).no_headers = 1;
			}
			obj = fh_shared_handle(s);
			prepared = obj != NULL && !EG(exception);
		} zend_end_try();
	}

	if (prepared) {
		atomic_fetch_or(&s->state, FH_ST_RUNNING);
	}
	fh_thread_lock(t);
	if (prepared) {
		t->os_thread = pthread_self();
		t->interrupt = &EG(vm_interrupt);
	}
	t->failed = !prepared;
	t->prepared = true;
	fh_thread_notify(t);
	pthread_mutex_unlock(&t->mutex);
	if (atomic_load(&t->killed)) {
		zend_atomic_bool_store(&EG(vm_interrupt), true);
	}

	zend_first_try {
		if (prepared) {
			fh_run(s, obj);
			if (instanceof_function(obj->ce, fh_ce_worker)) {
				fh_worker_loop(t, obj);
			}
		}
		if (EG(exception)) {
			zend_clear_exception();
		}
	} zend_end_try();
	fh_thread_lock(t);
	t->released = true;
	pthread_mutex_unlock(&t->mutex);
	zend_first_try {
		if (obj) {
			OBJ_RELEASE(obj);
		}
		/* From here on the object may be gone. */
		FHG(current_object) = NULL;
		fh_shared_release_slot(s);
	} zend_end_try();

	php_request_shutdown(NULL);
	fh_copy_finish();

	SG(request_info).argc = 0;
	SG(request_info).argv = NULL;
	SG(request_info).path_translated = NULL;
	SG(server_context) = NULL;
	FHG(current) = NULL;

	pthread_mutex_lock(&fh_running_lock);
	if (t->run_prev) {
		t->run_prev->run_next = t->run_next;
	} else {
		fh_running = t->run_next;
	}
	if (t->run_next) {
		t->run_next->run_prev = t->run_prev;
	}
	pthread_mutex_unlock(&fh_running_lock);

	fh_thread_lock(t);
	t->interrupt = NULL;
	t->finished = true;
	fh_thread_notify(t);
	pthread_mutex_unlock(&t->mutex);
	fh_thread_free(t);
}

fh_start_result fh_thread_start(fh_object *o, zend_long options) {
	fh_shared *s = o->shared;
	fh_thread *t = s->thread;

	if (t->creator != FHG(context) || t == FHG(current)) {
		return FH_START_CONTEXT;
	}
	fh_thread_lock(t);
	bool started = t->started;
	t->started = true;
	pthread_mutex_unlock(&t->mutex);
	if (started) {
		return FH_START_TWICE;
	}

	fh_job job = {
		.object = s, .thread = t, .options = options,
		.server_context = SG(server_context),
		.argc = SG(request_info).argc, .argv = SG(request_info).argv,
		.path_translated = SG(request_info).path_translated,
	};
	if (!VCWD_GETCWD(job.cwd, sizeof(job.cwd))) {
		job.cwd[0] = '\0';
	}
	job.source = fh_source_capture(options, o->std.ce);

	fh_shared_addref(s);
	atomic_fetch_add_explicit(&t->refs, 1, memory_order_relaxed);
	int rc = fh_os_thread_run(&job);
	bool failed = false;
	if (rc == 0) {
		fh_thread_lock(t);
		while (!t->prepared) {
			fh_thread_await(t);
		}
		failed = t->failed;
		pthread_mutex_unlock(&t->mutex);
	} else {
		fh_shared_release(s);
		fh_thread_free(t);
	}
	fh_source_free(job.source);

	if (rc != 0) {
		fh_thread_lock(t);
		t->started = false;
		pthread_mutex_unlock(&t->mutex);
		return rc == EAGAIN ? FH_START_RESOURCES : FH_START_FAILED;
	}

	/* Whatever happens to the object, the context waits for its threads. */
	fh_child *child = pemalloc(sizeof(*child), 1);
	atomic_fetch_add_explicit(&t->refs, 1, memory_order_relaxed);
	child->thread = t;
	child->next = FHG(children);
	FHG(children) = child;

	/* Forget children that are done, or the list would grow forever. */
	for (fh_child **link = &child->next; *link;) {
		fh_child *c = *link;
		fh_thread_lock(c->thread);
		bool finished = c->thread->finished;
		pthread_mutex_unlock(&c->thread->mutex);
		if (!finished) {
			break; /* amortized: only a run of finished ones is removed */
		}
		*link = c->next;
		fh_thread_free(c->thread);
		free(c);
	}
	return failed ? FH_START_FAILED : FH_START_OK;
}
/* }}} */

/* {{{ worker stack */
/* temporary: the caller has no variable for the object, as in stack(new Task). This
 * has to be known in advance: the worker may be done before the caller has let go
 * of its handle, and would take that for somebody who is interested. */
/* Everything that is not finished yet: what stack() has added and what the worker has
 * already taken over. Both locks are held. */
static void fh_worker_lock(fh_thread *t) {
	fh_thread_lock(t);
	fh_lock_acquire(&t->taken_lock);
}

static void fh_worker_unlock(fh_thread *t) {
	fh_lock_release(&t->taken_lock);
	pthread_mutex_unlock(&t->mutex);
}

/* Returns the number of waiting tasks if counted is set, else 0, and -1 if the worker
 * does not take any more. */
zend_long fh_worker_stack(fh_shared *worker, fh_shared *object, bool temporary, bool counted) {
	fh_thread *t = worker->thread;
	zend_long count = -1;
	fh_task *task = pemalloc(sizeof(*task), 1);

	task->keep = temporary && atomic_load_explicit(&object->refs, memory_order_relaxed) == 1;
	fh_shared_addref(object);
	task->object = object;
	if (!atomic_load_explicit(&worker->compound, memory_order_relaxed)) {
		atomic_store_explicit(&worker->compound, true, memory_order_relaxed);
	}
	fh_thread_lock(t);
	/* After a kill() nobody would ever execute it. */
	if (!t->shutdown && !t->finished && !atomic_load(&t->killed)) {
		fh_tasks_push(&t->queue, task);
		count = 0;
		if (counted) {
			fh_lock_acquire(&t->taken_lock);
			count = t->queue.count + t->taken.count;
			fh_lock_release(&t->taken_lock);
		}
		if (atomic_load(&t->idle)) {
			fh_thread_notify(t); /* else it looks at the queue before it waits */
		}
		task = NULL;
	}
	pthread_mutex_unlock(&t->mutex);
	if (task) {
		fh_shared_release(object);
		free(task);
	}
	return count;
}

/* Removes the first task with this object, or all tasks. */
static void fh_tasks_remove(fh_task_list *q, fh_shared *object, fh_task_list *removed) {
	fh_task_list kept = {0};
	fh_task *task;
	while ((task = fh_tasks_pop(q))) {
		fh_tasks_push(!object || (!removed->head && task->object == object) ? removed : &kept, task);
	}
	*q = kept;
}

zend_long fh_worker_unstack(fh_shared *worker, fh_shared *object) {
	fh_thread *t = worker->thread;
	fh_task_list removed = {0};

	fh_worker_lock(t);
	fh_tasks_remove(&t->taken, object, &removed);
	fh_tasks_remove(&t->queue, object, &removed);
	zend_long count = t->taken.count + t->queue.count;
	fh_worker_unlock(t);
	fh_tasks_clear(&removed);
	return count;
}

zend_long fh_worker_stacked(fh_shared *worker) {
	fh_thread *t = worker->thread;
	fh_worker_lock(t);
	zend_long count = t->taken.count + t->queue.count;
	fh_worker_unlock(t);
	return count;
}

fh_shared *fh_worker_take_finished(fh_shared *worker) {
	fh_thread *t = worker->thread;
	fh_thread_lock(t);
	atomic_store_explicit(&t->collects, true, memory_order_relaxed);
	fh_task *task = fh_tasks_pop(&t->done);
	pthread_mutex_unlock(&t->mutex);
	if (!task) {
		return NULL;
	}
	fh_shared *object = task->object;
	free(task);
	return object;
}

void fh_worker_return_finished(fh_shared *worker, fh_shared *object) {
	fh_thread *t = worker->thread;
	fh_task *task = pemalloc(sizeof(*task), 1);
	task->object = object;
	task->keep = true;
	task->linked = false;
	fh_thread_lock(t);
	fh_tasks_push(&t->done, task);
	pthread_mutex_unlock(&t->mutex);
}

/* For the cycle collector: a worker refers to the tasks in its queues. */
void fh_worker_pause(fh_thread *t) { fh_worker_lock(t); }
void fh_worker_resume(fh_thread *t) { fh_worker_unlock(t); }

void fh_worker_each_task(fh_thread *t, void (*fn)(fh_shared *, void *), void *arg) {
	for (fh_task *task = t->taken.head; task; task = task->next) {
		fn(task->object, arg);
	}
	for (fh_task *task = t->queue.head; task; task = task->next) {
		fn(task->object, arg);
	}
	for (fh_task *task = t->done.head; task; task = task->next) {
		fn(task->object, arg);
	}
}

void fh_worker_drop_tasks(fh_thread *t) {
	fh_task *task;
	do {
		fh_worker_lock(t);
		(task = fh_tasks_pop(&t->taken)) || (task = fh_tasks_pop(&t->queue)) || (task = fh_tasks_pop(&t->done));
		fh_worker_unlock(t);
		if (task) {
			fh_shared *object = task->object;
			free(task);
			fh_shared_release_slot(object);
		}
	} while (task);
}

/* Tasks collect() still has to deal with: queued, running or finished. */
zend_long fh_worker_uncollected(fh_shared *worker) {
	fh_thread *t = worker->thread;
	fh_worker_lock(t);
	zend_long count = t->done.count;
	if (!t->finished) {
		count += t->taken.count + t->queue.count;
		if (t->started && !atomic_load(&t->idle)) {
			count++;
		}
	}
	fh_worker_unlock(t);
	return count;
}
/* }}} */

/* {{{ lifecycle */
void fh_thread_minit(void) {
	struct sigaction sa, old;
	if (sigaction(FH_KILL_SIGNAL, NULL, &old) == 0 && old.sa_handler == SIG_DFL) {
		memset(&sa, 0, sizeof(sa));
		sa.sa_handler = fh_kill_handler; /* no SA_RESTART on purpose */
		sigemptyset(&sa.sa_mask);
		sigaction(FH_KILL_SIGNAL, &sa, NULL);
	}
	zend_string *name = zend_string_init("worker", sizeof("worker") - 1, 1);
	fh_worker_name = fh_string_intern(name);
	zend_string_release_ex(name, 1);
	fh_may_spin = sysconf(_SC_NPROCESSORS_ONLN) > 1;
	fh_cond_init(&fh_cache_cond);
	fh_previous_interrupt = zend_interrupt_function;
	zend_interrupt_function = fh_interrupt;
	zend_observer_error_register(fh_error_observer);
	pthread_atfork(fh_fork_prepare, fh_fork_parent, fh_fork_child);
}

void fh_thread_activate(void) {
	FHG(context) = atomic_fetch_add(&fh_contexts, 1);
	FHG(children) = NULL;
	FHG(task) = NULL;
}

/* Kills everything that is still running, no matter who has started it. */
static void fh_running_kill(void) {
	uint32_t count = 0;

	pthread_mutex_lock(&fh_running_lock);
	for (fh_thread *t = fh_running; t; t = t->run_next) {
		count++;
	}
	fh_thread **list = count ? pemalloc(count * sizeof(*list), 1) : NULL;
	count = 0;
	for (fh_thread *t = fh_running; t; t = t->run_next) {
		atomic_fetch_add_explicit(&t->refs, 1, memory_order_relaxed);
		list[count++] = t;
	}
	pthread_mutex_unlock(&fh_running_lock);

	for (uint32_t i = 0; i < count; i++) {
		atomic_store_explicit(&list[i]->killed, true, memory_order_release);
		fh_thread_interrupt(list[i]);
		fh_thread_free(list[i]);
	}
	free(list);
}

/* Ends all threads; false if one of them is stuck. */
static bool fh_cache_close(void) {
	static uint64_t deadline;
	if (!deadline) {
		deadline = fh_now_us() + 5000000;
	}

	pthread_mutex_lock(&fh_cache_lock);
	fh_cache_closed = true;
	for (fh_os_thread *t = fh_cache_idle; t; t = t->next) {
		t->quit = true;
		fh_os_thread_wake(t);
	}
	fh_cache_idle = NULL;
	while (fh_os_threads > 0) {
		/* Only detached threads and their children can be left. */
		pthread_mutex_unlock(&fh_cache_lock);
		fh_running_kill();
		pthread_mutex_lock(&fh_cache_lock);
		if (fh_os_threads > 0
		 && fh_cond_wait(&fh_cache_cond, &fh_cache_lock, 20000) == ETIMEDOUT
		 && fh_os_threads > 0 && fh_now_us() > deadline) {
			pthread_mutex_unlock(&fh_cache_lock);
			return false;
		}
	}
	bool has_zombie = fh_cache_has_zombie;
	fh_cache_has_zombie = false;
	pthread_mutex_unlock(&fh_cache_lock);
	if (has_zombie) {
		pthread_join(fh_cache_zombie, NULL);
	}
	deadline = 0;
	return true;
}

void fh_thread_deactivate(void) {
	fh_child *child, *detached = NULL;
	while ((child = FHG(children))) {
		fh_thread *t = child->thread;
		FHG(children) = child->next;
		if (fh_thread_begin_join(t)) {
			fh_thread_wait_finished(t);
		} else if (!FHG(current)) {
			child->next = detached;
			detached = child;
			continue;
		}
		fh_thread_free(t);
		free(child);
	}
	/* Detached threads must not outlive the engine, but the others may have
	 * needed them until now. */
	while ((child = detached)) {
		fh_thread *t = child->thread;
		detached = child->next;
		fh_thread_lock(t);
		bool stop = t->detached && !t->finished;
		pthread_mutex_unlock(&t->mutex);
		if (stop) {
			fh_thread_kill_ex(t);
		}
		fh_thread_free(t);
		free(child);
	}
	/* Extensions loaded after us are shut down before us, while our threads would
	 * still use them. The command line runs one request only: end them now. */
	if (!FHG(current) && strcmp(sapi_module.name, "cli") == 0) {
		fh_cache_close();
	}
}

void fh_thread_mshutdown(void) {
	if (fh_threads_lost || !fh_cache_close()) {
		/* Either a detached thread is stuck in a system call; the engine cannot be
		 * dismantled underneath it. Or the threads that own parts of the engine
		 * did not survive a fork(). Leave the rest to the kernel. */
		fflush(NULL);
		_exit(EG(exit_status));
	}
	zend_interrupt_function = fh_previous_interrupt;
}
/* }}} */
