/*
 * fhreads - fast threads for PHP
 *
 * Shared contract between all translation units. Three rules hold everywhere:
 *
 *  1. Nothing reachable from an fh_shared ever points into a thread's Zend heap.
 *  2. A thread only touches its own Zend heap. The single exception is
 *     fh_context_inherit(), which reads the creator's heap while the creator is
 *     blocked in Thread::start().
 *  3. No PHP code, no destructor and no Zend allocation that may bail out runs
 *     while a store lock is held.
 */
#ifndef PHP_FHREADS_H
#define PHP_FHREADS_H

#ifdef HAVE_CONFIG_H
# include "config.h"
#endif

#include "php.h"
#include "zend_closures.h"
#include "zend_enum.h"
#include "zend_exceptions.h"
#include "zend_interfaces.h"
#include "ext/spl/spl_exceptions.h"

#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>

#ifndef ZTS
# error "fhreads requires a thread safe (ZTS) build of PHP"
#endif
#if PHP_VERSION_ID < 80600
# error "fhreads requires PHP 8.6 or newer"
#endif
#if ZEND_USE_ABS_CONST_ADDR || ZEND_USE_ABS_JMP_ADDR
# error "fhreads requires a 64-bit platform"
#endif

#define PHP_FHREADS_VERSION "1.0.0-dev"

extern zend_module_entry fhreads_module_entry;
#define phpext_fhreads_ptr &fhreads_module_entry

/* ------------------------------------------------------------------ sync.c */

#if defined(__has_feature)
# if __has_feature(thread_sanitizer)
#  define FH_TSAN 1
# endif
#elif defined(__SANITIZE_THREAD__)
# define FH_TSAN 1
#endif

/* Short, non-recursive lock protecting one object's property store. */
#if defined(FH_TSAN)
typedef pthread_mutex_t fh_lock;
# define fh_lock_init(l)    pthread_mutex_init((l), NULL)
# define fh_lock_destroy(l) pthread_mutex_destroy(l)
# define fh_lock_acquire(l) pthread_mutex_lock(l)
# define fh_lock_release(l) pthread_mutex_unlock(l)
#elif defined(__APPLE__)
# include <os/lock.h>
typedef os_unfair_lock fh_lock;
# define fh_lock_init(l)    (*(l) = OS_UNFAIR_LOCK_INIT)
# define fh_lock_destroy(l) ((void) 0)
# define fh_lock_acquire(l) os_unfair_lock_lock(l)
# define fh_lock_release(l) os_unfair_lock_unlock(l)
#elif defined(__linux__)
typedef _Atomic uint32_t fh_lock; /* 0 free, 1 held, 2 held with waiters */
# define fh_lock_init(l)    atomic_init((l), 0)
# define fh_lock_destroy(l) ((void) 0)
void fh_lock_wait(fh_lock *l);
void fh_lock_wake(fh_lock *l);
static zend_always_inline void fh_lock_acquire(fh_lock *l) {
	uint32_t expected = 0;
	if (UNEXPECTED(!atomic_compare_exchange_strong_explicit(l, &expected, 1, memory_order_acquire, memory_order_relaxed))) {
		fh_lock_wait(l);
	}
}
static zend_always_inline void fh_lock_release(fh_lock *l) {
	if (UNEXPECTED(atomic_exchange_explicit(l, 0, memory_order_release) == 2)) {
		fh_lock_wake(l);
	}
}
#else
typedef pthread_mutex_t fh_lock;
# define fh_lock_init(l)    pthread_mutex_init((l), NULL)
# define fh_lock_destroy(l) pthread_mutex_destroy(l)
# define fh_lock_acquire(l) pthread_mutex_lock(l)
# define fh_lock_release(l) pthread_mutex_unlock(l)
#endif

typedef struct _fh_thread fh_thread;
typedef struct _fh_shared fh_shared;
typedef struct _fh_monitor fh_monitor;

/* Identity of the calling thread; unique among live threads, never 0. */
static zend_always_inline uintptr_t fh_self(void) { return (uintptr_t) pthread_self(); }

/* pthread_atfork(): every module takes its global locks before and releases them in
 * both processes, so that they are usable and consistent in the child. */
typedef enum { FH_FORK_PREPARE, FH_FORK_PARENT, FH_FORK_CHILD } fh_fork_phase;

/* Conditions on the monotonic clock; timeout in microseconds, 0 waits forever. */
void fh_cond_init(pthread_cond_t *cond);
int fh_cond_wait(pthread_cond_t *cond, pthread_mutex_t *mutex, zend_long timeout);
uint64_t fh_now_us(void);
/* On that clock, 0 is never; timeout > 0. */
uint64_t fh_deadline(zend_long timeout);
extern uint32_t fh_forks; /* grows in the child of a fork() */

/* Recursive monitor behind synchronized()/wait()/notify(). */
fh_monitor *fh_monitor_new(void);
void fh_monitor_free(fh_monitor *m);
void fh_monitor_enter(fh_monitor *m);
void fh_monitor_leave(fh_monitor *m);
/* Leaves whatever recursion depth the calling thread holds (bailout cleanup). */
void fh_monitor_abandon(fh_monitor *m);
/* timeout in microseconds, 0 waits forever. Returns false on timeout or kill.
 * Never returns spuriously. Enters the monitor itself if the caller did not. */
bool fh_monitor_wait(fh_monitor *m, zend_long timeout);
void fh_monitor_notify(fh_monitor *m, bool all);
bool fh_monitor_has_waiters(fh_monitor *m);
bool fh_monitor_try_wake(fh_monitor *m, pthread_cond_t *cond);

/* Spinning takes about as long as sleeping and waking up would cost, so it can at most
 * double that. The score remembers whether it helped lately, that is, if whoever we wait
 * for is running and quick. If not, only every 16th attempt spins. Races on the score do
 * no harm. */
#define FH_SPIN_ROUNDS 64
#ifdef __x86_64__
# define FH_SPIN_PAUSE 2 /* 40 ns each since Skylake */
#else
# define FH_SPIN_PAUSE 8 /* 10 ns each on Apple silicon */
#endif
static zend_always_inline void fh_cpu_relax(void) {
#if defined(__x86_64__)
	__builtin_ia32_pause();
#elif defined(__aarch64__)
	__asm__ __volatile__("isb");
#endif
}
static zend_always_inline void fh_spin_pause(uint32_t round) {
	for (uint32_t i = 0, n = MIN(round + 1, FH_SPIN_PAUSE); i < n; i++) {
		fh_cpu_relax();
	}
}
uint32_t fh_spin_begin(_Atomic int8_t *score); /* the number of rounds, may be 0 */
void fh_spin_end(_Atomic int8_t *score, bool success);

/* A thread that sleeps until another one wakes it; kill() interrupts it. */
typedef struct _fh_sleeper {
	struct _fh_sleeper *next; /* for lists of the user */
	pthread_cond_t cond;
	bool awake;
} fh_sleeper;
void fh_sleeper_init(fh_sleeper *w);
void fh_sleeper_destroy(fh_sleeper *w);
/* m is only the place to sleep at, it does not matter who owns it. Returns false if the
 * deadline has passed (0 for none) or the thread was killed. With certain, fh_wake() is
 * going to be called for sure and has to be waited for. */
bool fh_sleep(fh_monitor *m, fh_sleeper *w, uint64_t deadline, bool certain);
/* w may be gone afterwards. */
void fh_wake(fh_monitor *m, fh_sleeper *w);

/* Validated integer handles for the Mutex and Cond classes. */
typedef enum { FH_HANDLE_MUTEX = 1, FH_HANDLE_COND = 2 } fh_handle_kind;
zend_long fh_handle_create(fh_handle_kind kind);          /* 0 on failure */
bool fh_handle_is_valid(zend_long handle, fh_handle_kind kind);
int fh_handle_destroy(zend_long handle, fh_handle_kind kind); /* 0, EINVAL or EBUSY */
/* All of them return 0 or an error of errno.h, EINVAL for an invalid handle. */
int fh_handle_lock(zend_long mutex, bool try);
int fh_handle_unlock(zend_long mutex);
int fh_handle_signal(zend_long cond, bool all);
int fh_handle_wait(zend_long cond, zend_long mutex, zend_long timeout);
void fh_handles_fork(fh_fork_phase phase);
void fh_handles_shutdown(void);

/* ----------------------------------------------------------------- value.c */

/*
 * Shared representation: a zval that lives in malloc() memory and is owned by
 * exactly one slot. Scalars are stored as is. Everything else:
 *
 *   IS_STRING     persistent zend_string (or a permanent interned one)
 *   IS_ARRAY      persistent HashTable whose values are shared zvals
 *                 (for both, gc.refcount counts slots and is atomic)
 *   FH_T_OBJECT   Z_PTR = fh_shared*, one reference held
 *   FH_T_BOX      Z_PTR = fh_box*, one reference held
 *   FH_T_PLAIN    Z_PTR = fh_plain*, not owned; only valid inside a graph box
 */
#define FH_T_OBJECT 0x21
#define FH_T_BOX    0x22
#define FH_T_PLAIN  0x23

typedef struct _fh_box {
	atomic_uint refs;
	uint8_t kind;
} fh_box;

/* Converts a local value. Must not be called with a store lock held.
 * On failure returns false; throws unless silent. dst is then undefined. */
bool fh_value_save(zval *dst, zval *src, bool silent);
/* Creates a local value from a shared one. The caller guarantees that src stays
 * alive and unchanged. On failure dst is null, false is returned, exception set. */
bool fh_value_load(zval *dst, const zval *src);
/* Duplicates a shared value for a second slot; only takes a reference, so it is
 * cheap and may be called with a store lock held. */
void fh_value_dup(zval *dst, const zval *src);
/* Releases a shared value. Never call with a store lock held. */
void fh_value_free(zval *v);
/* Values that are cheaper to cache than to load again. */
static zend_always_inline bool fh_value_is_scalar(const zval *v) { return Z_TYPE_P(v) < IS_STRING; }
bool fh_value_is_true(const zval *v);

/* True if v is only reachable through its slot, i.e. nobody is loading it. */
bool fh_value_is_exclusive(const zval *v);
/* False for plain objects: every read yields a new copy, which may be modified. */
bool fh_value_is_cacheable(const zval *v);
/* Calls fn for every shared object directly referenced by a shared value. */
void fh_value_each_object(const zval *v, void (*fn)(fh_shared *, void *), void *arg);
/* Larger strings and arrays together with their local copy, see value.c. */
#define FH_TWINS 16
typedef struct {
	zval shared, local; /* a reference to both is held unless undefined */
} fh_twin;
/* The local copy of a shared string or array, if there is one. */
bool fh_twin_load(zval *dst, const zval *src);
/* Blocks that the thread has freed and will use again, see value.c. */
#define FH_BLOCK_CLASSES (11 * 8)
/* Called from RINIT/RSHUTDOWN by way of fh_object_(de)activate(). */
void fh_value_activate(void);
void fh_value_deactivate(void);
/* False if an array that was just loaded may contain objects. */
bool fh_array_is_data(const HashTable *ht);
void fh_value_minit(void);
void fh_value_mshutdown(void);
void fh_value_fork(fh_fork_phase phase);

/* Local string <-> persistent string. Permanent interned strings pass through. */
zend_string *fh_string_save(zend_string *s);
zend_string *fh_string_load(zend_string *s);
void fh_string_free(zend_string *s);
/* Process-wide table for a bounded set of names (declared members). Never freed
 * before MSHUTDOWN, so the result may be used from any thread. */
zend_string *fh_string_intern(zend_string *s);

/* ------------------------------------------------------------------ copy.c */

/*
 * Immutable, thread independent copy of user code. A snapshot never refers to a
 * Zend heap, only to itself, to internal classes and to OPcache SHM.
 */
typedef struct _fh_snapshot fh_snapshot;

/* Snapshot of a class including every user class it depends on by pointer
 * (parents, interfaces). Must be called by a thread owning ce. */
fh_snapshot *fh_snapshot_class(zend_class_entry *ce);
/* The snapshot's own copy of the class, only for looking at its members. */
const zend_class_entry *fh_snapshot_ce(const fh_snapshot *snap);
/* Declares the class in the calling thread, reusing classes that already exist
 * there by name. Static values are loaded as well, which may run user code
 * (autoloaders, __wakeup) and create handles: never call it with a store lock
 * held. Returns NULL on failure. */
zend_class_entry *fh_snapshot_declare_class(fh_snapshot *snap);
/* Snapshot of a closure's op_array (code only: no bound variables, no scope). */
fh_snapshot *fh_snapshot_function(const zend_op_array *op_array);
/* Returns a function definition owned by the calling thread's current request,
 * suitable for zend_create_closure(). The snapshot must stay alive. */
zend_function *fh_snapshot_load_function(fh_snapshot *snap);
void fh_snapshot_free(fh_snapshot *snap);

/*
 * Transfer of the creator's context into a new thread.
 *
 * capture() runs in the creator. It stores every *value* (user constants,
 * current static properties and static variables, globals) in shared
 * representation via fh_value_save(silent) and remembers where the *structures*
 * (class table, function table, ini, included files, map_ptr) are.
 * inherit() runs in the new thread after php_request_startup() while the creator
 * is still blocked; it may read those structures but never write to them.
 * options is a mask of FH_INHERIT_* / FH_ALLOW_*; must_have is the class of the
 * thread object and is transferred even with FH_INHERIT_NONE.
 */
typedef struct _fh_source fh_source;
fh_source *fh_source_capture(zend_long options, zend_class_entry *must_have);
void fh_context_inherit(fh_source *src);
void fh_source_free(fh_source *src); /* creator, after inherit() has finished */
/* Per request bookkeeping of copy.c, called from RINIT/RSHUTDOWN. */
void fh_copy_activate(void);
void fh_copy_deactivate(void);
/* The same after php_request_shutdown() of a thread that inherited a context. */
void fh_copy_finish(void);
void fh_copy_fork(fh_fork_phase phase);

/* ---------------------------------------------------------------- object.c */

/* Identifies a class across threads. */
typedef struct _fh_class {
	atomic_uint refs;
	atomic_uint locals;      /* how many of them belong to a class_local table */
	uint32_t flags;          /* FH_CLS_* */
	zend_string *name;       /* persistent */
	zend_string *lc_name;    /* persistent, key in the class table */
	zend_class_entry *ce;    /* internal classes only, else NULL */
	_Atomic(fh_snapshot *) snapshot;  /* set by fh_class_publish() */
	_Atomic(HashTable *) defaults;    /* template for new objects */
} fh_class;

#define FH_CLS_DESTRUCTOR   (1u << 0)
#define FH_CLS_COUNT        (1u << 1) /* count() overridden */
#define FH_CLS_OFFSET_GET   (1u << 2)
#define FH_CLS_OFFSET_SET   (1u << 3)
#define FH_CLS_OFFSET_HAS   (1u << 4)
#define FH_CLS_OFFSET_UNSET (1u << 5)
#define FH_CLS_ITERATOR     (1u << 6) /* getIterator() overridden */
#define FH_CLS_THREADED     (1u << 7)

/* The calling thread's reference for one of its classes (borrowed). */
fh_class *fh_class_of(zend_class_entry *ce);
/* Makes the class loadable by other threads. ce is the caller's own copy. */
void fh_class_publish(fh_class *cls, zend_class_entry *ce);
/* Finds or declares the class in the calling thread, NULL with exception. Asks the
 * autoloader first unless it is a Threaded class. */
zend_class_entry *fh_class_resolve(fh_class *cls);
void fh_class_release(fh_class *cls);
/* Records that dst (a class of the calling thread) was copied from the class
 * known as cls, so that both sides keep using the same fh_class. inherit() looks
 * cls up in the creator's FHG(class_info): fh_ptr_key(ce) -> fh_class*. */
void fh_class_associate(zend_class_entry *dst, fh_class *cls);

struct _fh_shared {
	atomic_uint refs;             /* handles, slots, running threads */
	fh_lock lock;                 /* guards props and everything below */
	_Atomic uint64_t version;     /* bumped by every modification of props */
	_Atomic uint32_t count;       /* members in props, for reading without the lock */
	HashTable props;              /* shared zvals; keys are persistent */
	_Atomic uint64_t excl_owner;  /* context holding an explicit Threaded::lock() */
	atomic_bool excl_used;        /* lock() was called at least once, never reset */
	uint32_t excl_depth;
	fh_shared *excl_next;         /* list of the owner, FHG(locked) */
	atomic_uint state;            /* FH_ST_* */
	_Atomic(fh_monitor *) monitor;/* created on demand */
	fh_class *cls;
	fh_thread *thread;            /* only for Thread and Worker */
	struct _fh_error *error;      /* why run() was terminated */
	atomic_bool compound;         /* has ever stored an array or object */
	fh_shared *next;              /* deferred release list */
	zval run;                     /* closure given to Threaded::from() */
	atomic_uint gc_state;         /* gc.c: 1 while buffered as a candidate */
	fh_shared *gc_next, *gc_prev;
	uint32_t gc_index, gc_internal;
	atomic_bool destructed;       /* __destruct() has run */
	struct _fh_queue *queue;      /* only for Fhreads\Queue */
	_Atomic int64_t integer;      /* only for Fhreads\Atomic */
};

/* fh_shared.state */
#define FH_ST_RUNNING    (1u << 0)
#define FH_ST_ERROR      (1u << 1)
#define FH_ST_DONE       (1u << 2) /* run() was executed by a worker */

/* What getTerminationInfo() reports; malloc()ed. */
typedef struct _fh_error {
	char *scope, *function, *file, *message;
	zend_long line;
} fh_error;
void fh_error_free(fh_error *error);
/* A copy the caller has to free, or NULL. */
fh_error *fh_error_get(fh_shared *s);

/* Thread local handle. Its declared property slots stay IS_UNDEF forever so
 * that VM and JIT fast paths always end up in our handlers. */
typedef struct _fh_object {
	fh_shared *shared;
	HashTable *cache;       /* local values, valid while cache_version matches */
	uint64_t cache_version;
	uint64_t miss_version;
	uint64_t context;       /* context this handle was created by; 0 if it only
	                         * received the object from elsewhere */
	uint64_t table_version; /* of std.properties, see fh_get_properties() */
	bool detached;          /* reference to shared already dropped */
	bool unlisted;          /* no longer in FHG(handles) */
	bool lend;              /* FHG(lend) */
	zend_object std;
} fh_object;

static zend_always_inline fh_object *fh_from_obj(zend_object *obj) {
	return (fh_object *) ((char *) obj - offsetof(fh_object, std));
}
#define FH_THIS() fh_from_obj(Z_OBJ_P(ZEND_THIS))

extern zend_class_entry *fh_ce_threaded, *fh_ce_volatile, *fh_ce_thread, *fh_ce_worker;
extern zend_class_entry *fh_ce_collectable, *fh_ce_pool, *fh_ce_mutex, *fh_ce_cond;
extern zend_class_entry *fh_ce_queue, *fh_ce_atomic;

static zend_always_inline bool fh_is_threaded_ce(const zend_class_entry *ce) {
	return instanceof_function(ce, fh_ce_threaded);
}

void fh_object_minit(void);
void fh_object_activate(void);
/* End of a request: runs what is left of the destructors while PHP code can
 * still be executed, then releases the bookkeeping. */
void fh_object_sweep(void);
void fh_object_deactivate(void);
void fh_object_mshutdown(void);
void fh_object_fork_child(void);

bool fh_offset_get(zend_object *obj, zval *offset, zval *rv);
void fh_offset_set(zend_object *obj, zval *offset, zval *value);
bool fh_offset_exists(zend_object *obj, zval *offset);
void fh_offset_unset(zend_object *obj, zval *offset);

static zend_always_inline void fh_shared_addref(fh_shared *s) {
	atomic_fetch_add_explicit(&s->refs, 1, memory_order_relaxed);
}
void fh_shared_release(fh_shared *s);
/* Gives up a reference unless it is the last one, which only fh_shared_release() can
 * do. Never runs user code, so it may be called with a lock held. */
bool fh_shared_leave(fh_shared *s);
/* Gives up a reference that may have been the last one from outside to a cycle. */
void fh_shared_release_slot(fh_shared *s);
/* Goes on with interrupted releases after a fatal error was caught. */
void fh_release_recover(void);
/* Returns the calling thread's handle for s with one reference added; NULL with
 * exception if the class cannot be resolved. */
zend_object *fh_shared_handle(fh_shared *s);
fh_monitor *fh_shared_monitor(fh_shared *s);

/* Store lock that also respects an explicit Threaded::lock() of others and completes
 * the store of a queue. */
#define FH_EXCL_QUEUE UINT64_MAX /* excl_owner of all queues, which have no lock() */
void fh_store_lock_contended(fh_shared *s);
static zend_always_inline void fh_store_lock(fh_shared *s) {
	fh_lock_acquire(&s->lock);
	if (UNEXPECTED(atomic_load_explicit(&s->excl_owner, memory_order_relaxed) != 0)) {
		fh_store_lock_contended(s);
	}
}
static zend_always_inline void fh_store_unlock(fh_shared *s) { fh_lock_release(&s->lock); }

/* Where a member was found last time, see fh_find_hinted(). */
typedef struct { uint32_t store, cache; } fh_hints;

/* A member of the store: integer key if str is NULL. str is a local string. */
typedef struct _fh_key {
	zend_string *str;
	zend_ulong h;
	const zend_property_info *info; /* declared property or NULL */
	fh_hints *hints;                /* in the opcode's cache slot, or NULL */
} fh_key;

/* Property store. All of them take the store lock themselves. */
bool fh_store_write(fh_object *o, const fh_key *key /* NULL appends */, zval *value, bool add_only);
bool fh_store_delete(fh_object *o, const fh_key *key);
bool fh_store_take(fh_object *o, bool last, zval *value, fh_key *key); /* shift/pop */
void fh_store_chunk(fh_object *o, zend_long size, bool preserve, zval *return_value);
bool fh_store_merge(fh_object *o, zval *from, bool overwrite);
uint32_t fh_store_count(fh_shared *s);
HashTable *fh_store_to_array(fh_object *o);
/* Releases what this context has locked explicitly. */
void fh_store_unlock_all(void);
bool fh_store_explicit_lock(fh_shared *s);
bool fh_store_explicit_unlock(fh_shared *s);
zend_object_iterator *fh_get_iterator(zend_class_entry *ce, zval *object, int by_ref);
zend_object *fh_create_object(zend_class_entry *ce);
/* The second one is for classes whose store PHP code may only read. */
extern zend_object_handlers fh_handlers, fh_sealed_handlers;
void fh_sealed_error(zend_class_entry *ce);

/* A member that was copied out of the store. */
typedef struct {
	zend_string *key; /* persistent, owned */
	zend_ulong h;
	zval value;       /* shared value, owned */
} fh_member;

/* The single steps of adding and taking elements, for queue.c. The caller of "locked"
 * and "changed" holds the store lock. */
bool fh_store_prepare(fh_shared *s, zval *value, zval *stored); /* false: exception */
void fh_store_changed(fh_shared *s);
/* There must be an element. Returns the version before. */
uint64_t fh_store_take_locked(fh_shared *s, bool last, fh_member *m);
/* Loads and frees the value, not the key. */
void fh_store_deliver(fh_object *o, fh_member *m, uint64_t version, zval *value);

/* ---------------------------------------------------------------- queue.c */

typedef struct _fh_queue fh_queue;
fh_queue *fh_queue_new(const fh_queue *from /* or NULL */);
void fh_queue_free(fh_queue *q);
/* Moves all elements to the store, whose lock is held. */
void fh_queue_gather(fh_shared *s);
typedef enum { FH_PUT_OK, FH_PUT_TIMEOUT, FH_PUT_CLOSED, FH_PUT_FAILED /* exception */ } fh_put_result;
/* Not limited: waits as long as it takes. */
fh_put_result fh_queue_put(fh_object *o, zval *value, bool limited, zend_long timeout);
void fh_queue_take(fh_object *o, zval *value, bool limited, zend_long timeout);
void fh_queue_close(fh_shared *s);
void fh_queue_set_capacity(fh_shared *s, zend_long capacity /* 0: unbounded */);

/* ------------------------------------------------------------------- gc.c */

/* Finds unreachable cycles between shared objects. An object becomes a candidate
 * when a reference goes away although others still refer to it. fh_gc_leave() gives
 * up a reference and makes s a candidate; if it is the last one, it does nothing and
 * returns false. Use fh_shared_leave() or fh_shared_release_slot(). */
bool fh_gc_leave(fh_shared *s);
/* Starts a collection if enough candidates have piled up in the list s belongs to.
 * Only uses the address, s may be gone already. */
void fh_gc_maybe_run(const fh_shared *s);
/* Must be called before a candidate is freed. */
void fh_gc_forget(fh_shared *s);
typedef enum {
	FH_GC_AUTO,     /* enough candidates have piled up */
	FH_GC_EXPLICIT, /* gc_collect_cycles() */
	FH_GC_EXIT,     /* PHP code no longer runs in this thread, so its handles do
	                 * not keep anything alive */
} fh_gc_mode;
zend_long fh_gc_run(fh_gc_mode mode);
void fh_gc_fork(fh_fork_phase phase, bool threads_lost);
void fh_gc_minit(void);
void fh_gc_mshutdown(void);
static zend_always_inline bool fh_gc_is_buffered(fh_shared *s) {
	return atomic_load_explicit(&s->gc_state, memory_order_acquire) != 0;
}

/* ---------------------------------------------------------------- thread.c */

#define FH_INHERIT_NONE      0x00000000
#define FH_INHERIT_INI       0x00000001
#define FH_INHERIT_CONSTANTS 0x00000010
#define FH_INHERIT_FUNCTIONS 0x00000100
#define FH_INHERIT_CLASSES   0x00001000
#define FH_INHERIT_INCLUDES  0x00010000
#define FH_INHERIT_COMMENTS  0x00100000
#define FH_INHERIT_ALL       0x00111111
#define FH_ALLOW_GLOBALS     0x01000000
#define FH_ALLOW_HEADERS     0x10000000

void fh_thread_minit(void);
void fh_thread_mshutdown(void);
void fh_thread_activate(void);
/* RSHUTDOWN of any context: joins the threads it started. */
void fh_thread_deactivate(void);

fh_thread *fh_thread_new(void);
void fh_thread_free(fh_thread *t);
/* Implicit join when the creator drops the last handle. */
void fh_thread_handle_dtor(fh_object *o);

typedef enum { FH_START_OK, FH_START_CONTEXT, FH_START_TWICE, FH_START_RESOURCES, FH_START_FAILED } fh_start_result;
fh_start_result fh_thread_start(fh_object *o, zend_long options);
typedef enum { FH_JOIN_OK, FH_JOIN_CONTEXT, FH_JOIN_NOT_JOINABLE } fh_join_result;
fh_join_result fh_thread_join(fh_shared *s);
bool fh_thread_detach(fh_shared *s);
bool fh_thread_kill(fh_shared *s);

bool fh_thread_is_started(fh_thread *t);
bool fh_thread_is_joined(fh_thread *t);
/* Joined, and it really has ended. */
bool fh_thread_is_over(fh_thread *t);
bool fh_thread_is_working(fh_thread *t);
bool fh_thread_is_shutdown(fh_thread *t);
zend_ulong fh_thread_id(fh_thread *t);
zend_ulong fh_thread_creator_id(fh_thread *t);
/* The Thread object running the calling thread, NULL on foreign threads. */
fh_shared *fh_thread_current(void);

/* Calls the closure given to Threaded::from(), if there is one. */
bool fh_call_from(fh_shared *s, zend_object *obj, zval *return_value);
void fh_call_bound(zval *closure, zend_object *obj, zval *return_value, HashTable *args);

/* Worker stack. stack() returns -1 once the worker was shut down. */
zend_long fh_worker_stack(fh_shared *worker, fh_shared *task, bool temporary, bool counted);
zend_long fh_worker_unstack(fh_shared *worker, fh_shared *task /* NULL for all */);
zend_long fh_worker_stacked(fh_shared *worker);
/* Takes a finished task that waits for collection; NULL if there is none. */
fh_shared *fh_worker_take_finished(fh_shared *worker);
void fh_worker_return_finished(fh_shared *worker, fh_shared *task);
zend_long fh_worker_uncollected(fh_shared *worker);
/* For the cycle collector. */
void fh_worker_pause(fh_thread *t);
void fh_worker_resume(fh_thread *t);
/* The worker is paused. */
void fh_worker_each_task(fh_thread *t, void (*fn)(fh_shared *, void *), void *arg);
void fh_worker_drop_tasks(fh_thread *t);

/* True if the calling thread was asked to terminate by Thread::kill(). */
bool fh_thread_killed(void);
void fh_thread_check_kill(void);
/* What the calling thread is about to wait for, so that kill() can wake it. m is
 * NULL in Cond::wait(). */
void fh_thread_set_waiting(fh_monitor *m, pthread_cond_t *cond);

/* ----------------------------------------------------------------- module */

ZEND_BEGIN_MODULE_GLOBALS(fhreads)
	HashTable handles;         /* fh_shared* -> zend_object* (weak) */
	HashTable class_info;      /* zend_class_entry* -> fh_class* */
	HashTable class_local;     /* fh_class* -> zend_class_entry* */
	uint32_t class_local_max;  /* sweep class_local when it has grown to this */
	HashTable copy_functions;  /* copy.c: snapshot/opcodes caches */
	HashTable copy_opcodes;
	HashTable streams;         /* box id -> resource handle, see value.c */
	fh_shared *release_queue;  /* defers nested frees */
	fh_shared *freeing;        /* being freed; left behind by a fatal error */
	fh_shared *locked;         /* objects held by Threaded::lock() */
	zval written;              /* what write_property() returned last */
	zval lent;                 /* what read_property() returned last, see fh_lend() */
	fh_twin twins[FH_TWINS];           /* by address of the shared value */
	uint8_t twin_of_local[FH_TWINS];   /* index in twins by local address */
	uint8_t twin_check;
	size_t twin_space;                 /* bytes in all twins */
	void *stock[FH_BLOCK_CLASSES];     /* lists of free blocks */
	size_t stock_space;                /* bytes that still fit in */
	bool lend;                 /* the JIT may be active */
	bool releasing;
	const zend_execute_data *error_frame; /* see fh_in_error_handler() */
	bool active;
	uint64_t context;          /* unique id of this request */
	fh_thread *current;        /* NULL on threads we did not start */
	fh_shared *current_object; /* its Thread object */
	fh_shared *task;           /* object whose run() is executing */
	struct _fh_child *children;/* threads started by this context */
	zend_long thread_cache;    /* INI: idle threads kept for reuse */
ZEND_END_MODULE_GLOBALS(fhreads)

ZEND_EXTERN_MODULE_GLOBALS(fhreads)
#define FHG(v) ZEND_MODULE_GLOBALS_ACCESSOR(fhreads, v)

#if defined(ZTS) && defined(COMPILE_DL_FHREADS)
ZEND_TSRMLS_CACHE_EXTERN()
#endif

static zend_always_inline zend_ulong fh_ptr_key(const void *p) {
	return (zend_ulong) (uintptr_t) p >> 3;
}

#endif /* PHP_FHREADS_H */
