/*
 * Conversion between local zvals and the shared representation.
 *
 * Shared values are immutable once stored; only their reference counts change,
 * atomically. That is why a slot can be duplicated under the store lock and
 * converted after the lock was released.
 */
#include "../php_fhreads.h"
#include "zend_call_stack.h"
#include "zend_lazy_objects.h"
#include "php_network.h"
#include "ext/standard/file.h"

#include <fcntl.h>
#include <unistd.h>

#if defined(__has_include)
# if __has_include("ext/sockets/php_sockets.h")
/* php_config.h only knows a sockets extension that is part of PHP, the header is empty without this. */
#  ifndef HAVE_SOCKETS
#   define HAVE_SOCKETS 1
#  endif
#  include "ext/sockets/php_sockets.h"
#  define FH_HAVE_SOCKETS 1
# endif
#endif

/* {{{ boxes */
enum { FH_BOX_GRAPH = 1, FH_BOX_ENUM, FH_BOX_STREAM, FH_BOX_SOCKET };

/* A plain object or closure inside a graph. */
typedef struct _fh_plain {
	struct _fh_plain *next;
	uint32_t index;
	uint8_t type;            /* FH_PLAIN_* */
	bool partial;            /* __sleep() named the members to copy */
	bool wakeup;
	uint32_t closure_flags;
	fh_class *cls;           /* class; scope of a closure */
	fh_class *called_scope;
	zval this_val;           /* $this of a closure */
	fh_snapshot *snapshot;
	zend_string *function;   /* named function behind a first class callable */
	zval data;
} fh_plain;

enum { FH_PLAIN_PROPERTIES = 1, FH_PLAIN_MAGIC, FH_PLAIN_SERIALIZABLE, FH_PLAIN_CLOSURE };

/* All plain objects reachable from one saved value, so that cycles and shared
 * nodes survive the transfer. */
typedef struct {
	fh_box box;
	uint32_t count;
	fh_plain *nodes;
	zval root;
} fh_graph;

typedef struct {
	fh_box box;
	fh_class *cls;
	zend_string *name;
} fh_enum;

typedef struct {
	fh_box box;
	zend_ulong id;
	int fd;
	bool socket;
	bool blocked;
	struct timeval timeout;
	char transport[8];
	char mode[8];
	zval options;            /* context options */
} fh_stream;

typedef struct {
	fh_box box;
	int fd, type, error, blocking;
} fh_socket;

static _Atomic uint64_t fh_stream_ids = 1;

/* Mirrors the private struct in Zend/zend_closures.c. */
typedef struct {
	zend_object std;
	zend_function func;
	zend_object *this_ptr;
	zend_class_entry *called_scope;
	zif_handler orig_internal_handler;
} fh_zend_closure;
/* }}} */

/* {{{ atomic reference counts of shared strings and arrays */
static zend_always_inline void fh_rc_add(zend_refcounted_h *gc) {
	__atomic_fetch_add(&gc->refcount, 1, __ATOMIC_RELAXED);
}

static zend_always_inline bool fh_rc_del(zend_refcounted_h *gc) {
	if (__atomic_load_n(&gc->refcount, __ATOMIC_ACQUIRE) == 1) {
		return true;
	}
	return __atomic_fetch_sub(&gc->refcount, 1, __ATOMIC_ACQ_REL) == 1;
}
/* }}} */

/* {{{ blocks of shared strings and arrays
 *
 * Every thread keeps some of the blocks it has freed, so overwriting a member again
 * and again uses the same memory, which is still in the CPU cache, and does without
 * malloc(). A block may be freed by another thread than the one that allocated it:
 * then it stays there, or goes back to malloc() if that thread has enough. */
#if defined(__SANITIZE_ADDRESS__) || defined(FH_TSAN)
# define FH_STOCK 0 /* would hide errors */
#elif defined(__has_feature)
# if __has_feature(address_sanitizer)
#  define FH_STOCK 0
# endif
#endif
#ifndef FH_STOCK
# define FH_STOCK 1
#endif
#define FH_BLOCK_MAX (32 << (FH_BLOCK_CLASSES / 8))
#define FH_STOCK_BYTES (256 * 1024)

/* Rounds size (more than 32) up to one of eight steps per power of two. */
static zend_always_inline uint32_t fh_block_class(size_t *size) {
	uint32_t shift = 63 - 3 - __builtin_clzll(*size - 1);
	size_t step = ((*size - 1) >> shift) + 1; /* 9..16 */
	*size = step << shift;
	return (shift - 2) * 8 + (uint32_t) step - 9;
}

static zend_always_inline void *fh_block_alloc(size_t size) {
	if (FH_STOCK && size > 32 && size <= FH_BLOCK_MAX) {
		uint32_t class = fh_block_class(&size);
		void **block = FHG(stock)[class];
		if (block) {
			FHG(stock)[class] = *block;
			FHG(stock_space) += size;
			return block;
		}
	}
	return pemalloc(size, 1);
}

/* size is the one given to fh_block_alloc(). */
static zend_always_inline void fh_block_free(void *p, size_t size) {
	if (FH_STOCK && size > 32 && size <= FH_BLOCK_MAX) {
		uint32_t class = fh_block_class(&size);
		if (size <= FHG(stock_space)) { /* 0 while no request is active */
			*(void **) p = FHG(stock)[class];
			FHG(stock)[class] = p;
			FHG(stock_space) -= size;
			return;
		}
	}
	free(p);
}

void fh_value_activate(void) {
	memset(FHG(twins), 0, sizeof(FHG(twins)));
	FHG(twin_space) = 0;
	memset(FHG(stock), 0, sizeof(FHG(stock)));
	FHG(stock_space) = FH_STOCK_BYTES;
}
/* }}} */

/* {{{ strings */
static zend_always_inline bool fh_string_is_permanent(const zend_string *s) {
	return (GC_FLAGS(s) & (IS_STR_INTERNED | IS_STR_PERMANENT)) == (IS_STR_INTERNED | IS_STR_PERMANENT);
}

zend_string *fh_string_save(zend_string *s) {
	if (fh_string_is_permanent(s)) {
		return s;
	}
	zend_string *copy = zend_string_init(ZSTR_VAL(s), ZSTR_LEN(s), 1);
	ZSTR_H(copy) = zend_string_hash_val(s);
	return copy;
}

zend_string *fh_string_load(zend_string *s) {
	if (fh_string_is_permanent(s)) {
		return s;
	}
	if (ZSTR_LEN(s) <= 1) {
		return ZSTR_LEN(s) ? ZSTR_CHAR((zend_uchar) ZSTR_VAL(s)[0]) : ZSTR_EMPTY_ALLOC();
	}
	zend_string *copy = zend_string_init(ZSTR_VAL(s), ZSTR_LEN(s), 0);
	ZSTR_H(copy) = ZSTR_H(s);
	return copy;
}

void fh_string_free(zend_string *s) {
	if (!ZSTR_IS_INTERNED(s) && fh_rc_del(&s->gc)) {
		free(s);
	}
}

static HashTable fh_names;
static pthread_mutex_t fh_names_lock = PTHREAD_MUTEX_INITIALIZER;

void fh_value_fork(fh_fork_phase phase) {
	if (phase == FH_FORK_PREPARE) {
		pthread_mutex_lock(&fh_names_lock);
	} else {
		pthread_mutex_unlock(&fh_names_lock);
	}
}

zend_string *fh_string_intern(zend_string *s) {
	if (fh_string_is_permanent(s)) {
		return s;
	}
	zend_string_hash_val(s);
	pthread_mutex_lock(&fh_names_lock);
	zend_string *name = zend_hash_find_ptr(&fh_names, s);
	if (!name) {
		name = zend_string_init(ZSTR_VAL(s), ZSTR_LEN(s), 1);
		zend_string_hash_val(name);
		GC_ADD_FLAGS(name, IS_STR_INTERNED | IS_STR_PERMANENT);
		zend_hash_add_new_ptr(&fh_names, name, name);
	}
	pthread_mutex_unlock(&fh_names_lock);
	return name;
}

void fh_value_minit(void) {
	zend_hash_init(&fh_names, 256, NULL, NULL, 1);
}

void fh_value_mshutdown(void) {
	zend_string *name;
	ZEND_HASH_FOREACH_PTR(&fh_names, name) {
		free(name);
	} ZEND_HASH_FOREACH_END();
	zend_hash_destroy(&fh_names);
}
/* }}} */

/* What the values of an array are at most. Local arrays are marked when they are
 * loaded, which is only meaningful as long as nobody else has touched them. */
#define FH_HT_CONTENT(ht) ((ht)->u.v._unused2)
#define FH_HT_ANY     0
#define FH_HT_DATA    1 /* strings and arrays of them, no objects */
#define FH_HT_SCALAR  2 /* nothing refcounted: can be copied with memcpy() */
#define FH_HT_FLAT    4 /* added to one of them: see fh_flat, only shared arrays */

/* An array that contains only scalars, strings and such arrays, which is nearly
 * every array, is stored in one block: the tables, keys and strings follow each
 * other in it. Only the outermost array is counted, and all is freed at once. */
typedef struct {
	size_t size;        /* of the block */
	atomic_bool loaded; /* see fh_loaded_before() */
	HashTable ht;
} fh_flat;

static zend_always_inline fh_flat *fh_flat_of(const HashTable *ht) {
	return (fh_flat *) ((char *) ht - offsetof(fh_flat, ht));
}

/* Shared strings have one more byte than others, see fh_loaded_before(). */
#define FH_STRING_SIZE(len) _ZSTR_STRUCT_SIZE((len) + 1)

static zend_always_inline atomic_bool *fh_string_mark(zend_string *s) {
	return (atomic_bool *) &ZSTR_VAL(s)[ZSTR_LEN(s) + 1];
}

/* {{{ duplicate and free */
void fh_value_dup(zval *dst, const zval *src) {
	ZVAL_COPY_VALUE(dst, src);
	switch (Z_TYPE_P(src)) {
		case IS_STRING:
			if (!ZSTR_IS_INTERNED(Z_STR_P(src))) {
				fh_rc_add(&Z_STR_P(src)->gc);
			}
			break;
		case IS_ARRAY:
			if (!(GC_FLAGS(Z_ARR_P(src)) & GC_IMMUTABLE)) {
				fh_rc_add(&Z_ARR_P(src)->gc);
			}
			break;
		case FH_T_OBJECT:
			fh_shared_addref(Z_PTR_P(src));
			break;
		case FH_T_BOX:
			atomic_fetch_add_explicit(&((fh_box *) Z_PTR_P(src))->refs, 1, memory_order_relaxed);
			break;
	}
}

static void fh_plain_free(fh_plain *node) {
	fh_value_free(&node->data);
	fh_value_free(&node->this_val);
	if (node->cls) {
		fh_class_release(node->cls);
	}
	if (node->called_scope) {
		fh_class_release(node->called_scope);
	}
	if (node->snapshot) {
		fh_snapshot_free(node->snapshot);
	}
	if (node->function) {
		fh_string_free(node->function);
	}
	free(node);
}

static void fh_box_free(fh_box *box) {
	switch (box->kind) {
		case FH_BOX_GRAPH: {
			fh_graph *graph = (fh_graph *) box;
			fh_value_free(&graph->root);
			for (fh_plain *node = graph->nodes, *next; node; node = next) {
				next = node->next;
				fh_plain_free(node);
			}
			break;
		}
		case FH_BOX_ENUM:
			fh_class_release(((fh_enum *) box)->cls);
			fh_string_free(((fh_enum *) box)->name);
			break;
		case FH_BOX_STREAM:
			close(((fh_stream *) box)->fd);
			fh_value_free(&((fh_stream *) box)->options);
			break;
		case FH_BOX_SOCKET:
			close(((fh_socket *) box)->fd);
			break;
	}
	free(box);
}

void fh_value_free(zval *v) {
	switch (Z_TYPE_P(v)) {
		case IS_STRING: {
			zend_string *str = Z_STR_P(v);
			if (!ZSTR_IS_INTERNED(str) && fh_rc_del(&str->gc)) {
				fh_block_free(str, FH_STRING_SIZE(ZSTR_LEN(str)));
			}
			break;
		}
		case IS_ARRAY: {
			HashTable *ht = Z_ARR_P(v);
			if (!(GC_FLAGS(ht) & GC_IMMUTABLE) && fh_rc_del(&ht->gc)) {
				zval *item;
				if (FH_HT_CONTENT(ht) & FH_HT_FLAT) {
					fh_block_free(fh_flat_of(ht), fh_flat_of(ht)->size);
					break;
				}
				ZEND_HASH_FOREACH_VAL(ht, item) {
					fh_value_free(item);
				} ZEND_HASH_FOREACH_END();
				zend_hash_destroy(ht);
				free(ht);
			}
			break;
		}
		case FH_T_OBJECT:
			fh_shared_release_slot(Z_PTR_P(v));
			break;
		case FH_T_BOX: {
			fh_box *box = Z_PTR_P(v);
			if (atomic_fetch_sub_explicit(&box->refs, 1, memory_order_acq_rel) == 1) {
				fh_box_free(box);
			}
			break;
		}
	}
}

bool fh_value_is_true(const zval *v) {
	switch (Z_TYPE_P(v)) {
		case FH_T_OBJECT:
		case FH_T_PLAIN:
			return true;
		case FH_T_BOX: {
			fh_box *box = Z_PTR_P(v);
			return box->kind != FH_BOX_GRAPH || fh_value_is_true(&((fh_graph *) box)->root);
		}
		case IS_ARRAY:
			return zend_hash_num_elements(Z_ARRVAL_P(v)) != 0;
		default:
			return zend_is_true(v);
	}
}

void fh_value_each_object(const zval *v, void (*fn)(fh_shared *, void *), void *arg) {
	if (Z_TYPE_P(v) == FH_T_OBJECT) {
		fn(Z_PTR_P(v), arg);
	} else if (Z_TYPE_P(v) == IS_ARRAY) {
		zval *item;
		if (FH_HT_CONTENT(Z_ARRVAL_P(v)) != FH_HT_ANY) { /* flat or not */
			return;
		}
		ZEND_HASH_FOREACH_VAL(Z_ARRVAL_P(v), item) {
			fh_value_each_object(item, fn, arg);
		} ZEND_HASH_FOREACH_END();
	} else if (Z_TYPE_P(v) == FH_T_BOX && ((fh_box *) Z_PTR_P(v))->kind == FH_BOX_GRAPH) {
		fh_graph *graph = Z_PTR_P(v);
		fh_value_each_object(&graph->root, fn, arg);
		for (fh_plain *node = graph->nodes; node; node = node->next) {
			fh_value_each_object(&node->data, fn, arg);
			fh_value_each_object(&node->this_val, fn, arg);
		}
	}
}

/* True if v is only reachable through its slot, i.e. nobody is loading it. */
bool fh_value_is_exclusive(const zval *v) {
	if (Z_TYPE_P(v) == IS_ARRAY) {
		if (GC_FLAGS(Z_ARR_P(v)) & GC_IMMUTABLE) {
			return true;
		}
		return __atomic_load_n(&Z_ARR_P(v)->gc.refcount, __ATOMIC_ACQUIRE) == 1;
	}
	if (Z_TYPE_P(v) == FH_T_BOX) {
		return atomic_load_explicit(&((fh_box *) Z_PTR_P(v))->refs, memory_order_acquire) == 1;
	}
	return true;
}
/* }}} */

bool fh_value_is_cacheable(const zval *v) {
	if (Z_TYPE_P(v) != FH_T_BOX || ((fh_box *) Z_PTR_P(v))->kind != FH_BOX_GRAPH) {
		return true;
	}
	/* a closure that did not capture any plain object */
	fh_graph *graph = Z_PTR_P(v);
	return graph->count == 1 && graph->nodes->type == FH_PLAIN_CLOSURE && Z_TYPE(graph->root) == FH_T_PLAIN;
}

/* {{{ twins: a shared value and its local copy
 *
 * An object's local cache is lost with every modification of the object. This one
 * remembers for some larger strings and arrays which local value belongs to which
 * shared one. So a value is not copied again only because its neighbour has
 * changed, and storing it somewhere else takes a reference instead of a copy.
 *
 * Equal addresses mean equal values: a reference is held to both sides, so
 * neither address can be reused, and neither side ever changes. That is clear for
 * the shared one. The local one is
 *  - either a value we have loaded ourselves. User code has never seen it with a
 *    reference count of 1, so whoever wants to modify it makes a copy first;
 *  - or immutable (a literal), which lives until the end of the request.
 * A reference to any other value of the user would not be enough. The engine makes
 * the copy first and may then call an error handler, which could get us to take
 * our reference in the middle of a modification: zend_assign_to_string_offset(),
 * sort(), array_splice().
 *
 * Only plain data is kept: handles would delay destructors, and the contents of
 * references change.
 *
 * What is kept counts for memory_limit. A few small values do no harm, but large ones
 * have to go as soon as nobody else has them, and there may only be so many of them. */
#define FH_TWIN_MIN 256 /* bytes; less is copied as fast */
#define FH_TWIN_FEW (1024 * 1024)       /* up to here nobody has to look for unused ones */
#define FH_TWIN_SPACE (16 * 1024 * 1024) /* all of them, or a single larger array */

static zend_always_inline size_t fh_twin_hash(const void *p) {
	return ((uintptr_t) p >> 4 ^ (uintptr_t) p >> 9) % FH_TWINS;
}

static zend_always_inline bool fh_twin_is_eligible(const zval *shared) {
	if (Z_TYPE_P(shared) == IS_STRING) {
		return Z_STRLEN_P(shared) >= FH_TWIN_MIN && Z_STRLEN_P(shared) <= FH_TWIN_SPACE && !ZSTR_IS_INTERNED(Z_STR_P(shared));
	}
	return Z_TYPE_P(shared) == IS_ARRAY && (FH_HT_CONTENT(Z_ARRVAL_P(shared)) & FH_HT_FLAT)
		&& fh_flat_of(Z_ARRVAL_P(shared))->size >= FH_TWIN_MIN;
}

static zend_always_inline size_t fh_twin_size(const zval *shared) {
	return Z_TYPE_P(shared) == IS_STRING ? Z_STRLEN_P(shared) : fh_flat_of(Z_ARRVAL_P(shared))->size;
}

/* Most values are only loaded once. Only a hint, hence relaxed. */
static zend_always_inline bool fh_loaded_before(const zval *shared) {
	atomic_bool *mark = Z_TYPE_P(shared) == IS_STRING ? fh_string_mark(Z_STR_P(shared)) : &fh_flat_of(Z_ARRVAL_P(shared))->loaded;
	if (atomic_load_explicit(mark, memory_order_relaxed)) {
		return true;
	}
	atomic_store_explicit(mark, true, memory_order_relaxed);
	return false;
}

static zend_always_inline bool fh_is_only_reference(const zval *shared) {
	return __atomic_load_n(&Z_COUNTED_P(shared)->gc.refcount, __ATOMIC_RELAXED) == 1;
}

static void fh_twin_forget(fh_twin *twin) {
	zval local, shared;
	if (!Z_ISUNDEF(twin->shared)) {
		ZVAL_COPY_VALUE(&local, &twin->local);
		ZVAL_COPY_VALUE(&shared, &twin->shared);
		FHG(twin_space) -= fh_twin_size(&shared);
		ZVAL_UNDEF(&twin->shared);
		Z_PTR(twin->shared) = Z_PTR(twin->local) = NULL;
		zval_ptr_dtor_nogc(&local); /* plain data, and it must not run user code */
		fh_value_free(&shared);
	}
}

/* Lets go of values that nobody else has any more, one after the other. */
static void fh_twin_check(void) {
	fh_twin *twin = &FHG(twins)[FHG(twin_check)++ % FH_TWINS];
	if (!Z_ISUNDEF(twin->shared) && fh_is_only_reference(&twin->shared)) {
		fh_twin_forget(twin);
	}
}

static zend_never_inline void fh_twin_make_room(size_t size) {
	for (int i = 0; i < FH_TWINS; i++) {
		fh_twin *twin = &FHG(twins)[i];
		if (!Z_ISUNDEF(twin->shared) && fh_is_only_reference(&twin->shared)) {
			fh_twin_forget(twin);
		}
	}
	for (int i = 0; i < FH_TWINS && FHG(twin_space) + size > FH_TWIN_SPACE; i++) {
		fh_twin_forget(&FHG(twins)[i]);
	}
}

static zend_never_inline void fh_twin_add(const zval *local, const zval *shared) {
	fh_twin *twin = &FHG(twins)[fh_twin_hash(Z_PTR_P(shared))];
	fh_twin_forget(twin);
	FHG(twin_space) += fh_twin_size(shared);
	ZVAL_COPY(&twin->local, local);
	fh_value_dup(&twin->shared, shared);
	FHG(twin_of_local)[fh_twin_hash(Z_PTR_P(local))] = twin - FHG(twins);
}

bool fh_twin_load(zval *dst, const zval *src) {
	fh_twin *twin = &FHG(twins)[fh_twin_hash(Z_PTR_P(src))];
	if (Z_PTR(twin->shared) != Z_PTR_P(src)) {
		return false;
	}
	ZVAL_COPY(dst, &twin->local);
	return true;
}

static zend_always_inline bool fh_twin_save(zval *dst, const zval *src) {
	fh_twin *twin = &FHG(twins)[FHG(twin_of_local)[fh_twin_hash(Z_PTR_P(src))]];
	if (Z_PTR(twin->local) != Z_PTR_P(src)) {
		return false;
	}
	fh_value_dup(dst, &twin->shared);
	return true;
}

void fh_value_deactivate(void) {
	for (int i = 0; i < FH_TWINS; i++) {
		fh_twin_forget(&FHG(twins)[i]);
	}
	FHG(stock_space) = 0;
	for (int i = 0; i < FH_BLOCK_CLASSES; i++) {
		for (void **block = FHG(stock)[i], **next; block; block = next) {
			next = *block;
			free(block);
		}
		FHG(stock)[i] = NULL;
	}
}
/* }}} */

/* {{{ save */
typedef struct {
	size_t size;
	bool references;
} fh_flat_info;

typedef struct {
	bool silent;
	uint8_t depth;  /* of arrays that could not be stored flat */
	fh_graph *graph;
	HashTable memo; /* zend_object* -> fh_plain*, only valid if graph is set */
} fh_save;

static bool fh_save_value(fh_save *ctx, zval *dst, zval *src);

static zend_never_inline ZEND_COLD bool fh_save_failed(fh_save *ctx, const char *format, const char *what) {
	if (!ctx->silent && !EG(exception)) {
		zend_throw_exception_ex(spl_ce_RuntimeException, 0, format, what);
	}
	return false;
}

static bool fh_stack_exhausted(void) {
#ifdef ZEND_CHECK_STACK_LIMIT
	return zend_call_stack_overflowed(EG(stack_limit));
#else
	return false;
#endif
}

static zend_always_inline zend_string *fh_save_string(zend_string *s) {
	if (fh_string_is_permanent(s)) {
		return s;
	}
	zend_string *copy = fh_block_alloc(FH_STRING_SIZE(ZSTR_LEN(s)));
	GC_SET_REFCOUNT(copy, 1);
	GC_TYPE_INFO(copy) = GC_STRING | (IS_STR_PERSISTENT << GC_FLAGS_SHIFT);
	ZSTR_H(copy) = ZSTR_H(s);
	ZSTR_LEN(copy) = ZSTR_LEN(s);
	memcpy(ZSTR_VAL(copy), ZSTR_VAL(s), ZSTR_LEN(s) + 1);
	atomic_init(fh_string_mark(copy), false);
	return copy;
}

static HashTable *fh_new_array(uint32_t size) {
	HashTable *ht = pemalloc(sizeof(HashTable), 1);
	zend_hash_init(ht, size, NULL, NULL, 1);
	return ht;
}

static void fh_array_add(HashTable *ht, zend_string *key, zend_ulong h, zval *value) {
	if (key) {
		key = fh_string_save(key);
		zend_hash_add_new(ht, key, value);
		zend_string_release_ex(key, 1);
	} else {
		zend_hash_index_add_new(ht, h, value);
	}
}

static uint8_t fh_content_of(const zval *v) {
	if (Z_TYPE_P(v) < IS_STRING) {
		return FH_HT_SCALAR;
	}
	if (Z_TYPE_P(v) == IS_STRING || (Z_TYPE_P(v) == IS_ARRAY && ((GC_FLAGS(Z_ARR_P(v)) & GC_IMMUTABLE)
			|| FH_HT_CONTENT(Z_ARRVAL_P(v)) != FH_HT_ANY))) {
		return FH_HT_DATA;
	}
	return FH_HT_ANY;
}

/* {{{ flat arrays */
#define FH_IS_EMPTY_ARRAY(ht) ((ht)->nNumOfElements == 0 && (ht)->nNextFreeElement <= 0)
#define FH_FLAT_STRING(s) ZEND_MM_ALIGNED_SIZE(_ZSTR_STRUCT_SIZE(ZSTR_LEN(s)))

/* True if all of these values are scalars (or undefined). Without a branch per
 * value, which makes long lists of numbers much cheaper. */
static zend_always_inline bool fh_all_scalar(const zval *v, uint32_t count) {
	uint32_t seen = 0;
	for (const zval *end = v + count; v < end; v++) {
		seen |= Z_TYPE_INFO_P(v) + (0x80 - IS_STRING); /* sets a bit from 0x80 on */
	}
	return seen < 0x80;
}

/* Rows of a table usually have the very same key strings. Then a row takes them from
 * the row before it, which saves most of the work. prev must not have holes, so that
 * a position means the same in all copies of it. */
static zend_always_inline const HashTable *fh_flat_row(const HashTable *ht) {
	return HT_IS_PACKED(ht) || !HT_IS_WITHOUT_HOLES(ht) ? NULL : ht;
}

static zend_always_inline bool fh_same_key(const HashTable *prev, uint32_t i, const zend_string *key) {
	return prev && i < prev->nNumUsed && prev->arData[i].key == key;
}

/* The size of the block for src, or false if it contains anything else. */
static bool fh_flat_measure(fh_flat_info *info, const HashTable *src, const HashTable *prev) {
	bool packed = HT_IS_PACKED(src);
	uint32_t used = src->nNumUsed, size = src->nTableSize;
	const HashTable *row = NULL;

	if (UNEXPECTED(fh_stack_exhausted())) {
		return false;
	}
	info->size += sizeof(HashTable);
	if (src->nNumOfElements == 0) {
		return true;
	}
	if (packed) {
		info->size += HT_PACKED_SIZE_EX(used, HT_MIN_MASK);
		if (fh_all_scalar(src->arPacked, used)) {
			return true;
		}
	} else {
		if (size > HT_MIN_SIZE && src->nNumOfElements < size / 4) {
			return false; /* mostly empty, will be built anew */
		}
		info->size += HT_HASH_SIZE(src->nTableMask) + src->nNumOfElements * sizeof(Bucket);
	}
	for (uint32_t i = 0; i < used; i++) {
		const zval *v = packed ? &src->arPacked[i] : &src->arData[i].val;
		if (Z_TYPE_P(v) == IS_UNDEF) {
			continue;
		}
		if (!packed) {
			const zend_string *key = src->arData[i].key;
			if (key && !fh_string_is_permanent(key) && !fh_same_key(prev, i, key)) {
				info->size += FH_FLAT_STRING(key);
			}
		}
		if (Z_TYPE_P(v) < IS_STRING) {
			continue;
		}
		if (Z_TYPE_P(v) == IS_REFERENCE) {
			info->references = true;
			v = Z_REFVAL_P(v);
			if (Z_TYPE_P(v) == IS_ARRAY) {
				return false; /* it may contain itself */
			}
		}
		if (Z_TYPE_P(v) == IS_STRING) {
			if (!fh_string_is_permanent(Z_STR_P(v))) {
				info->size += FH_FLAT_STRING(Z_STR_P(v));
			}
		} else if (Z_TYPE_P(v) == IS_ARRAY) {
			if (FH_IS_EMPTY_ARRAY(Z_ARRVAL_P(v))) {
				continue;
			}
			if (!fh_flat_measure(info, Z_ARRVAL_P(v), row)) {
				return false;
			}
			row = fh_flat_row(Z_ARRVAL_P(v));
		} else if (Z_TYPE_P(v) > IS_STRING) {
			return false;
		}
	}
	return true;
}

static zend_string *fh_flat_string(char **pos, zend_string *s) {
	if (fh_string_is_permanent(s)) {
		return s;
	}
	zend_string *copy = (zend_string *) *pos;
	*pos += FH_FLAT_STRING(s);
	GC_SET_REFCOUNT(copy, 1);
	GC_TYPE_INFO(copy) = GC_STRING | (IS_STR_PERSISTENT << GC_FLAGS_SHIFT);
	ZSTR_H(copy) = ZSTR_H(s);
	ZSTR_LEN(copy) = ZSTR_LEN(s);
	memcpy(ZSTR_VAL(copy), ZSTR_VAL(s), ZSTR_LEN(s) + 1);
	return copy;
}

/* Nothing runs between measuring and this, so src is still the same. Returns NULL if
 * the stack is too small, as this needs more of it than measuring. */
static HashTable *fh_flat_fill(char **pos, const HashTable *src, const HashTable *prev, const HashTable *prev_copy) {
	HashTable *ht = (HashTable *) *pos;
	bool packed = HT_IS_PACKED(src), static_keys = true;
	uint32_t used = 0;
	uint8_t content = FH_HT_SCALAR;
	const HashTable *row = NULL, *row_copy = NULL;

	if (UNEXPECTED(fh_stack_exhausted())) {
		return NULL;
	}
	*pos += sizeof(HashTable);
	zend_hash_init(ht, HT_MIN_SIZE, NULL, NULL, 1);
	ht->nNextFreeElement = src->nNextFreeElement;
	if (src->nNumOfElements == 0) {
		FH_HT_CONTENT(ht) = FH_HT_SCALAR | FH_HT_FLAT;
		return ht;
	}

	ht->nTableSize = src->nTableSize;
	ht->nNumOfElements = src->nNumOfElements;
	if (packed) {
		while (ht->nTableSize > HT_MIN_SIZE && ht->nTableSize / 2 >= src->nNumUsed) {
			ht->nTableSize /= 2;
		}
		HT_FLAGS(ht) = HASH_FLAG_PACKED | HASH_FLAG_STATIC_KEYS;
		HT_SET_DATA_ADDR(ht, *pos);
		HT_HASH_RESET_PACKED(ht);
		*pos += HT_PACKED_SIZE_EX(src->nNumUsed, HT_MIN_MASK);
		if (fh_all_scalar(src->arPacked, src->nNumUsed)) {
			memcpy(ht->arPacked, src->arPacked, src->nNumUsed * sizeof(zval));
			ht->nNumUsed = src->nNumUsed;
			FH_HT_CONTENT(ht) = FH_HT_SCALAR | FH_HT_FLAT;
			return ht;
		}
	} else {
		ht->nTableMask = src->nTableMask;
		HT_FLAGS(ht) = 0;
		HT_SET_DATA_ADDR(ht, *pos);
		HT_HASH_RESET(ht);
		*pos += HT_HASH_SIZE(src->nTableMask) + src->nNumOfElements * sizeof(Bucket);
	}
	for (uint32_t i = 0; i < src->nNumUsed; i++) {
		const zval *v;
		zval *to;
		if (packed) {
			v = &src->arPacked[i];
			to = &ht->arPacked[used++];
		} else {
			/* Does not rely on the hash chains of src: they are incomplete while
			 * it is being sorted, and an error handler may store it then. */
			const Bucket *from = &src->arData[i];
			v = &from->val;
			if (Z_TYPE_P(v) == IS_UNDEF) {
				continue;
			}
			Bucket *b = &ht->arData[used];
			to = &b->val;
			b->h = from->h;
			b->key = NULL;
			if (from->key) {
				b->key = fh_same_key(prev, i, from->key) ? prev_copy->arData[i].key : fh_flat_string(pos, from->key);
				static_keys &= b->key == from->key;
			}
			uint32_t index = (uint32_t) b->h | ht->nTableMask;
			Z_NEXT_P(to) = HT_HASH(ht, index);
			HT_HASH(ht, index) = HT_IDX_TO_HASH(used);
			used++;
		}
		if (EXPECTED(Z_TYPE_P(v) < IS_STRING)) {
			ZVAL_COPY_VALUE(to, v);
			continue;
		}
		ZVAL_DEREF(v);
		if (Z_TYPE_P(v) == IS_STRING) {
			ZVAL_STR(to, fh_flat_string(pos, Z_STR_P(v)));
		} else if (Z_TYPE_P(v) != IS_ARRAY) {
			ZVAL_COPY_VALUE(to, v);
		} else if (FH_IS_EMPTY_ARRAY(Z_ARRVAL_P(v))) {
			ZVAL_EMPTY_ARRAY(to);
		} else {
			HashTable *copy = fh_flat_fill(pos, Z_ARRVAL_P(v), row, row_copy);
			if (UNEXPECTED(!copy)) {
				return NULL;
			}
			ZVAL_ARR(to, copy);
			row = fh_flat_row(Z_ARRVAL_P(v));
			row_copy = copy;
		}
		if (Z_REFCOUNTED_P(to)) {
			content = FH_HT_DATA;
		}
	}
	ht->nNumUsed = used;
	if (static_keys) {
		HT_FLAGS(ht) |= HASH_FLAG_STATIC_KEYS;
	}
	FH_HT_CONTENT(ht) = content | FH_HT_FLAT;
	return ht;
}

static bool fh_flat_save(zval *dst, const HashTable *src) {
	fh_flat_info info = { .size = offsetof(fh_flat, ht) };
	if (!fh_flat_measure(&info, src, NULL)) {
		return false;
	}
	fh_flat *flat = fh_block_alloc(info.size);
	atomic_init(&flat->loaded, false);
	char *pos = (char *) &flat->ht;
	flat->size = info.size;
	HashTable *ht = fh_flat_fill(&pos, src, NULL, NULL);
	if (UNEXPECTED(!ht)) {
		fh_block_free(flat, info.size); /* it owns nothing yet */
		return false;
	}
	ZVAL_ARR(dst, ht);
	ZEND_ASSERT(pos == (char *) flat + info.size);
	return true;
}
/* }}} */

static bool fh_save_array(fh_save *ctx, zval *dst, HashTable *src) {
	uint32_t count = zend_hash_num_elements(src);
	bool ok = true;
	uint8_t content = FH_HT_SCALAR;
	zval *item, value;

	if (count == 0 && src->nNextFreeElement <= 0) {
		ZVAL_EMPTY_ARRAY(dst);
		return true;
	}
	if (UNEXPECTED(fh_stack_exhausted())) {
		return fh_save_failed(ctx, "fhreads cannot store %s: nesting is too deep", "array");
	}
	/* Do not look through the innermost arrays over and over again. */
	if (ctx->depth < 4 && fh_flat_save(dst, src)) {
		return true;
	}

	ctx->depth++;
	HashTable *ht = fh_new_array(count);
	/* __serialize() of a nested object could modify src while we read it. */
	GC_TRY_ADDREF(src);

	if (HT_IS_PACKED(src) && HT_IS_WITHOUT_HOLES(src) && count) {
		zend_hash_real_init_packed(ht);
		ZEND_HASH_FILL_PACKED(ht) {
			ZEND_HASH_PACKED_FOREACH_VAL(src, item) {
				if (EXPECTED(Z_TYPE_P(item) < IS_STRING)) {
					ZEND_HASH_FILL_SET(item);
				} else {
					if (!fh_save_value(ctx, &value, item)) {
						ok = false;
						break;
					}
					content = MIN(content, fh_content_of(&value));
					ZEND_HASH_FILL_SET(&value);
				}
				ZEND_HASH_FILL_NEXT();
			} ZEND_HASH_FOREACH_END();
		} ZEND_HASH_FILL_END();
	} else {
		zend_string *key;
		zend_ulong h;
		ZEND_HASH_FOREACH_KEY_VAL_IND(src, h, key, item) {
			if (EXPECTED(Z_TYPE_P(item) < IS_STRING)) {
				fh_array_add(ht, key, h, item);
				continue;
			}
			if (!fh_save_value(ctx, &value, item)) {
				ok = false;
				break;
			}
			content = MIN(content, fh_content_of(&value));
			fh_array_add(ht, key, h, &value);
		} ZEND_HASH_FOREACH_END();
	}

	ctx->depth--;
	ht->nNextFreeElement = src->nNextFreeElement;
	FH_HT_CONTENT(ht) = content;
	if (!(GC_FLAGS(src) & GC_IMMUTABLE)) {
		if (GC_DELREF(src) == 0) {
			zend_array_destroy(src);
		}
	}

	ZVAL_ARR(dst, ht);
	if (!ok) {
		fh_value_free(dst);
		ZVAL_NULL(dst);
	}
	return ok;
}

static fh_class *fh_save_class(zend_class_entry *ce) {
	fh_class *cls = fh_class_of(ce);
	fh_class_publish(cls, ce);
	atomic_fetch_add_explicit(&cls->refs, 1, memory_order_relaxed);
	return cls;
}

static fh_plain *fh_save_node(fh_save *ctx, zend_object *obj, uint8_t type) {
	if (!ctx->graph) {
		ctx->graph = pecalloc(1, sizeof(fh_graph), 1);
		atomic_init(&ctx->graph->box.refs, 1);
		ctx->graph->box.kind = FH_BOX_GRAPH;
		ZVAL_UNDEF(&ctx->graph->root);
		zend_hash_init(&ctx->memo, 8, NULL, NULL, 0);
	}
	fh_plain *node = pecalloc(1, sizeof(fh_plain), 1);
	node->type = type;
	node->index = ctx->graph->count++;
	node->next = ctx->graph->nodes;
	ctx->graph->nodes = node;
	ZVAL_UNDEF(&node->data);
	ZVAL_UNDEF(&node->this_val);
	/* The reference keeps temporary objects from reusing the address. */
	GC_ADDREF(obj);
	zend_hash_index_add_new_ptr(&ctx->memo, (zend_ulong) (uintptr_t) obj, node);
	return node;
}

static bool fh_save_member(fh_save *ctx, HashTable *data, zend_object *obj, zend_string *name, zval *member) {
	zval local, value;
	bool ok;

	ZVAL_COPY(&local, member);
	ok = fh_save_value(ctx, &value, &local);
	zval_ptr_dtor(&local);
	if (!ok && !EG(exception) && instanceof_function(obj->ce, zend_ce_throwable)
	 && zend_string_ends_with_literal(name, "trace")) {
		ZVAL_EMPTY_ARRAY(&value); /* arguments in a backtrace are not essential */
		ok = true;
	}
	if (ok) {
		fh_array_add(data, name, 0, &value);
	}
	return ok;
}

static bool fh_save_properties(fh_save *ctx, fh_plain *node, zend_object *obj) {
	zend_class_entry *ce = obj->ce;
	HashTable *data = fh_new_array(ce->default_properties_count);
	bool throwable = instanceof_function(ce, zend_ce_throwable);

	ZVAL_ARR(&node->data, data);
	for (int i = 0; i < ce->default_properties_count; i++) {
		zend_property_info *info = ce->properties_info_table[i];
		zval *slot = &obj->properties_table[i];
		if (!info || Z_ISUNDEF_P(slot)) {
			continue;
		}
		bool silent = ctx->silent;
		if (throwable && zend_string_ends_with_literal(info->name, "trace")) {
			ctx->silent = true;
		}
		bool ok = fh_save_member(ctx, data, obj, info->name, slot);
		ctx->silent = silent;
		if (!ok) {
			return false;
		}
	}
	if (obj->properties) {
		zend_string *key;
		zend_ulong h;
		zval *member, value;
		HashTable *props = obj->properties;
		bool ok = true;
		GC_TRY_ADDREF(props);
		ZEND_HASH_FOREACH_KEY_VAL(props, h, key, member) {
			if (Z_TYPE_P(member) == IS_INDIRECT) {
				continue;
			}
			if (!fh_save_value(ctx, &value, member)) {
				ok = false;
				break;
			}
			fh_array_add(data, key, h, &value);
		} ZEND_HASH_FOREACH_END();
		zend_array_release(props);
		return ok;
	}
	return true;
}

/* Copies the members named by __sleep(). */
static bool fh_save_sleep(fh_save *ctx, fh_plain *node, zend_object *obj, zend_function *sleep) {
	zval names, *name;
	bool ok = true;

	ZVAL_UNDEF(&names);
	zend_call_known_instance_method_with_0_params(sleep, obj, &names);
	if (EG(exception) || Z_TYPE(names) != IS_ARRAY) {
		zval_ptr_dtor(&names);
		return fh_save_failed(ctx, "fhreads cannot store %s: __sleep() should return an array", ZSTR_VAL(obj->ce->name));
	}

	node->partial = true;
	ZVAL_ARR(&node->data, fh_new_array(zend_hash_num_elements(Z_ARRVAL(names))));
	HashTable *props = zend_std_get_properties(obj);
	GC_TRY_ADDREF(props); /* user code may add properties meanwhile */
	ZEND_HASH_FOREACH_VAL(Z_ARRVAL(names), name) {
		zend_string *key, *str = zval_get_string(name);
		zval *member = zend_hash_find_ind(props, str);
		key = str;
		if (!member) {
			/* non-public members are stored under their mangled name */
			for (int i = 0; i < obj->ce->default_properties_count; i++) {
				zend_property_info *info = obj->ce->properties_info_table[i];
				if (info && zend_string_equals_cstr(str, zend_get_unmangled_property_name(info->name), strlen(zend_get_unmangled_property_name(info->name)))) {
					member = &obj->properties_table[i];
					key = info->name;
					break;
				}
			}
		}
		if (member && !Z_ISUNDEF_P(member) && !zend_hash_exists(Z_ARRVAL(node->data), key)) {
			ok = fh_save_member(ctx, Z_ARRVAL(node->data), obj, key, member);
		}
		zend_string_release(str);
		if (!ok) {
			break;
		}
	} ZEND_HASH_FOREACH_END();
	zend_array_release(props);
	zval_ptr_dtor(&names);
	return ok;
}

static bool fh_save_closure(fh_save *ctx, zval *dst, zend_object *obj) {
	fh_zend_closure *closure = (fh_zend_closure *) obj;
	zend_function *func = &closure->func;

	if ((func->common.fn_flags & ZEND_ACC_CALL_VIA_TRAMPOLINE)
	 || (func->type == ZEND_INTERNAL_FUNCTION && !func->common.function_name)) {
		return fh_save_failed(ctx, "fhreads cannot store %s: it wraps a magic method", "Closure");
	}

	fh_plain *node = fh_save_node(ctx, obj, FH_PLAIN_CLOSURE);
	node->closure_flags = func->common.fn_flags;
	if (func->common.scope) {
		node->cls = fh_save_class(func->common.scope);
	}
	if (closure->called_scope) {
		node->called_scope = fh_save_class(closure->called_scope);
	}
	/* The engine relies on $this in code that uses it. Other closures do not
	 * notice that a plain object is missing, and it might not be copyable. */
	if (closure->this_ptr && (fh_is_threaded_ce(closure->this_ptr->ce)
	 || func->type == ZEND_INTERNAL_FUNCTION
	 || (func->common.fn_flags & (ZEND_ACC_USES_THIS | ZEND_ACC_FAKE_CLOSURE)))) {
		zval object;
		ZVAL_OBJ(&object, closure->this_ptr);
		if (!fh_save_value(ctx, &node->this_val, &object)) {
			return false;
		}
	}
	if (func->type == ZEND_INTERNAL_FUNCTION || (func->common.fn_flags & ZEND_ACC_FAKE_CLOSURE)) {
		node->function = fh_string_save(func->common.function_name);
	}
	if (func->type == ZEND_USER_FUNCTION) {
		node->snapshot = fh_snapshot_function(&func->op_array);

		HashTable *vars = ZEND_MAP_PTR_GET(func->op_array.static_variables_ptr);
		if (vars && !(func->common.fn_flags & ZEND_ACC_FAKE_CLOSURE)) {
			HashTable *data = fh_new_array(zend_hash_num_elements(vars));
			zend_string *key;
			zval *var;
			ZVAL_ARR(&node->data, data);
			ZEND_HASH_MAP_FOREACH_STR_KEY_VAL(vars, key, var) {
				if (Z_TYPE_P(var) == IS_CONSTANT_AST || Z_ISUNDEF_P(var)) {
					continue;
				}
				if (!fh_save_member(ctx, data, obj, key, var)) {
					return false;
				}
			} ZEND_HASH_FOREACH_END();
		}
	}
	ZVAL_PTR(dst, node);
	Z_TYPE_INFO_P(dst) = FH_T_PLAIN;
	return true;
}

static bool fh_save_enum(zval *dst, zend_object *obj) {
	fh_enum *box = pecalloc(1, sizeof(*box), 1);
	atomic_init(&box->box.refs, 1);
	box->box.kind = FH_BOX_ENUM;
	box->cls = fh_save_class(obj->ce);
	box->name = fh_string_save(Z_STR_P(zend_enum_fetch_case_name(obj)));
	ZVAL_PTR(dst, box);
	Z_TYPE_INFO_P(dst) = FH_T_BOX;
	return true;
}

static int fh_dup_fd(int fd) {
	return fcntl(fd, F_DUPFD_CLOEXEC, 3);
}

static bool fh_save_socket(fh_save *ctx, zval *dst, zend_object *obj) {
#ifdef FH_HAVE_SOCKETS
	php_socket *socket = (php_socket *) ((char *) obj - offsetof(php_socket, std));
	int fd = socket->bsd_socket >= 0 ? fh_dup_fd(socket->bsd_socket) : -1;
	if (fd >= 0) {
		fh_socket *box = pecalloc(1, sizeof(*box), 1);
		atomic_init(&box->box.refs, 1);
		box->box.kind = FH_BOX_SOCKET;
		box->fd = fd;
		box->type = socket->type;
		box->error = socket->error;
		box->blocking = socket->blocking;
		ZVAL_PTR(dst, box);
		Z_TYPE_INFO_P(dst) = FH_T_BOX;
		return true;
	}
#endif
	return fh_save_failed(ctx, "fhreads cannot store a closed %s", "Socket");
}

static bool fh_save_object(fh_save *ctx, zval *dst, zend_object *obj) {
	zend_class_entry *ce = obj->ce;

	if (EXPECTED(fh_is_threaded_ce(ce))) {
		fh_shared *s = fh_from_obj(obj)->shared;
		fh_class_publish(s->cls, ce);
		fh_shared_addref(s);
		ZVAL_PTR(dst, s);
		Z_TYPE_INFO_P(dst) = FH_T_OBJECT;
		return true;
	}
	if (ce->ce_flags & ZEND_ACC_ENUM) {
		return fh_save_enum(dst, obj);
	}
	if (ctx->graph) {
		fh_plain *seen = zend_hash_index_find_ptr(&ctx->memo, (zend_ulong) (uintptr_t) obj);
		if (seen) {
			ZVAL_PTR(dst, seen);
			Z_TYPE_INFO_P(dst) = FH_T_PLAIN;
			return true;
		}
	}
	if (UNEXPECTED(fh_stack_exhausted())) {
		return fh_save_failed(ctx, "fhreads cannot store %s: nesting is too deep", ZSTR_VAL(ce->name));
	}
	if (ce == zend_ce_closure) {
		return fh_save_closure(ctx, dst, obj);
	}
	/* Anonymous classes are only unserializable because they have no usable name,
	 * which is no obstacle here. What counts is the class they extend. */
	zend_class_entry *named = ce;
	while (named && (named->ce_flags & ZEND_ACC_ANON_CLASS)) {
		named = named->parent;
	}
	if (named && (named->ce_flags & ZEND_ACC_NOT_SERIALIZABLE)) {
		if (ce->type == ZEND_INTERNAL_CLASS && zend_string_equals_literal(ce->name, "Socket")) {
			return fh_save_socket(ctx, dst, obj);
		}
		return fh_save_failed(ctx, "fhreads cannot store an instance of %s in a Threaded object", ZSTR_VAL(ce->name));
	}

	fh_plain *node = fh_save_node(ctx, obj, FH_PLAIN_PROPERTIES);
	bool ok;
	node->cls = fh_save_class(ce);
	if (ce->__serialize) {
		zval data;
		ZVAL_UNDEF(&data);
		node->type = FH_PLAIN_MAGIC;
		zend_call_known_instance_method_with_0_params(ce->__serialize, obj, &data);
		if (!EG(exception) && Z_TYPE(data) == IS_ARRAY) {
			ok = fh_save_array(ctx, &node->data, Z_ARRVAL(data));
		} else {
			ok = fh_save_failed(ctx, "%s::__serialize() must return an array", ZSTR_VAL(ce->name));
		}
		zval_ptr_dtor(&data);
	} else if (ce->serialize) {
		zval object;
		unsigned char *buf = NULL;
		size_t len = 0;
		node->type = FH_PLAIN_SERIALIZABLE;
		ZVAL_OBJ(&object, obj);
		ok = ce->serialize(&object, &buf, &len, NULL) == SUCCESS && !EG(exception) && buf;
		if (ok) {
			zend_string *str = zend_string_init((char *) buf, len, 0);
			ZVAL_STR(&node->data, fh_save_string(str));
			zend_string_release(str);
		} else {
			fh_save_failed(ctx, "fhreads cannot serialize an instance of %s", ZSTR_VAL(ce->name));
		}
		if (buf) {
			efree(buf);
		}
	} else {
		zend_function *sleep = zend_hash_find_ptr(&ce->function_table, ZSTR_KNOWN(ZEND_STR_SLEEP));
		node->wakeup = zend_hash_find_known_hash(&ce->function_table, ZSTR_KNOWN(ZEND_STR_WAKEUP)) != NULL;
		if (zend_object_is_lazy(obj)) {
			obj = zend_lazy_object_init(obj);
			if (!obj) {
				return false;
			}
		}
		ok = sleep ? fh_save_sleep(ctx, node, obj, sleep) : fh_save_properties(ctx, node, obj);
	}
	ZVAL_PTR(dst, node);
	Z_TYPE_INFO_P(dst) = FH_T_PLAIN;
	return ok;
}

/* The beginning of the private data of ext/openssl, which provides all TCP streams once it is loaded. */
typedef struct {
	php_netstream_data_t s;
	void *handle, *ctx;
	struct timeval connect_timeout;
	int enable_on_connect;  /* accepted connections get encrypted: ssl:// */
} fh_openssl_socket;

static bool fh_save_stream(fh_save *ctx, zval *dst, zval *src) {
	php_stream *stream = (php_stream *) zend_fetch_resource2(Z_RES_P(src), NULL, php_file_le_stream(), php_file_le_pstream());
	php_socket_t fd = -1;

	if (!stream) {
		const char *type = zend_rsrc_list_get_rsrc_type(Z_RES_P(src));
		return fh_save_failed(ctx, "fhreads cannot store a resource of type %s in a Threaded object", type ? type : "Unknown");
	}

	fh_stream *box = pecalloc(1, sizeof(*box), 1);
	atomic_init(&box->box.refs, 1);
	box->box.kind = FH_BOX_STREAM;
	ZVAL_UNDEF(&box->options);

	const char *label = stream->ops->label;
	if (strstr(label, "_socket")) {
		php_netstream_data_t *sock = (php_netstream_data_t *) stream->abstract;
		zval meta;
		array_init(&meta);
		php_stream_populate_meta_data(stream, &meta);
		bool crypto = zend_hash_str_exists(Z_ARRVAL(meta), ZEND_STRL("crypto"));
		zval_ptr_dtor(&meta);
		if (crypto) {
			free(box);
			return fh_save_failed(ctx, "fhreads cannot store %s: encryption is already active", "stream");
		}
		box->socket = true;
		box->blocked = sock->is_blocked;
		box->timeout = sock->timeout;
		fd = sock->socket;
		if (strncmp(label, "generic", 7) != 0) {
			size_t len = strcspn(label, "_");
			memcpy(box->transport, label, MIN(len, sizeof(box->transport) - 1));
			if (!strcmp(label + len, "_socket/ssl") && ((fh_openssl_socket *) sock)->enable_on_connect) {
				strcpy(box->transport, "ssl");
			}
		}
		php_stream_context *context = PHP_STREAM_CONTEXT(stream);
		if (context && Z_TYPE(context->options) == IS_ARRAY && !fh_value_save(&box->options, &context->options, true)) {
			ZVAL_UNDEF(&box->options);
		}
	} else if (stream->ops == &php_stream_stdio_ops) {
		int file = -1;
		php_stream_flush(stream);
		if (stream->readpos != stream->writepos) {
			php_stream_seek(stream, 0, SEEK_CUR); /* give back what was read ahead */
		}
		/* Not php_stream_cast(): it would reset the file offset, which all
		 * copies share, to the position this stream remembers. */
		if (stream->ops->cast(stream, PHP_STREAM_AS_FD, (void **) &file) == SUCCESS) {
			fd = file;
		}
		strncpy(box->mode, stream->mode, sizeof(box->mode) - 1);
	}

	box->fd = fd >= 0 ? fh_dup_fd(fd) : -1;
	if (box->fd < 0) {
		int error = errno;
		fh_value_free(&box->options);
		free(box);
		return fd >= 0
			? fh_save_failed(ctx, "fhreads cannot duplicate the descriptor of a stream: %s", strerror(error))
			: fh_save_failed(ctx, "fhreads cannot store a stream of type %s in a Threaded object", label);
	}

	/* Reading it back in this thread yields the original resource. */
	box->id = atomic_fetch_add_explicit(&fh_stream_ids, 1, memory_order_relaxed);
	zval handle;
	ZVAL_LONG(&handle, Z_RES_HANDLE_P(src));
	zend_hash_index_add_new(&FHG(streams), box->id, &handle);

	ZVAL_PTR(dst, box);
	Z_TYPE_INFO_P(dst) = FH_T_BOX;
	return true;
}

static bool fh_save_value(fh_save *ctx, zval *dst, zval *src) {
again:
	switch (Z_TYPE_P(src)) {
		case IS_UNDEF:
			ZVAL_NULL(dst);
			return true;
		case IS_NULL:
		case IS_FALSE:
		case IS_TRUE:
		case IS_LONG:
		case IS_DOUBLE:
			ZVAL_COPY_VALUE(dst, src);
			return true;
		case IS_STRING: {
			zend_string *str = fh_save_string(Z_STR_P(src));
			ZVAL_STR(dst, str);
			return true;
		}
		case IS_ARRAY:
			return fh_save_array(ctx, dst, Z_ARRVAL_P(src));
		case IS_OBJECT:
			return fh_save_object(ctx, dst, Z_OBJ_P(src));
		case IS_RESOURCE:
			return fh_save_stream(ctx, dst, src);
		case IS_REFERENCE:
			/* Only a reference can make an array contain itself. */
			if (Z_TYPE_P(Z_REFVAL_P(src)) == IS_ARRAY) {
				zend_reference *ref = Z_REF_P(src);
				if (GC_IS_RECURSIVE(ref)) {
					return fh_save_failed(ctx, "fhreads cannot store %s: it contains itself", "array");
				}
				GC_ADDREF(ref);
				GC_PROTECT_RECURSION(ref);
				bool ok = fh_save_array(ctx, dst, Z_ARRVAL(ref->val));
				GC_UNPROTECT_RECURSION(ref);
				if (GC_DELREF(ref) == 0) {
					rc_dtor_func((zend_refcounted *) ref);
				}
				return ok;
			}
			src = Z_REFVAL_P(src);
			goto again;
		case IS_INDIRECT:
			src = Z_INDIRECT_P(src);
			goto again;
		default:
			return fh_save_failed(ctx, "fhreads cannot store %s", zend_get_type_by_const(Z_TYPE_P(src)));
	}
}

bool fh_value_save(zval *dst, zval *src, bool silent) {
	if (EXPECTED(Z_TYPE_P(src) == IS_STRING)) {
		if (Z_STRLEN_P(src) < FH_TWIN_MIN || !fh_twin_save(dst, src)) {
			zend_string *str = fh_save_string(Z_STR_P(src));
			ZVAL_STR(dst, str);
			if (UNEXPECTED(!Z_REFCOUNTED_P(src)) && fh_twin_is_eligible(dst)) {
				fh_twin_add(src, dst);
			}
		}
		return true;
	}
	if (Z_TYPE_P(src) == IS_ARRAY && fh_twin_save(dst, src)) {
		return true;
	}

	fh_save ctx = { .silent = silent, .graph = NULL };
	zend_object *before = EG(exception);
	bool ok = fh_save_value(&ctx, dst, src);

	if (ctx.graph) {
		zend_ulong obj;
		if (ok) {
			ZVAL_COPY_VALUE(&ctx.graph->root, dst);
			ZVAL_PTR(dst, ctx.graph);
			Z_TYPE_INFO_P(dst) = FH_T_BOX;
		} else {
			fh_box_free(&ctx.graph->box);
		}
		ZEND_HASH_FOREACH_NUM_KEY(&ctx.memo, obj) {
			OBJ_RELEASE((zend_object *) (uintptr_t) obj);
		} ZEND_HASH_FOREACH_END();
		zend_hash_destroy(&ctx.memo);
	}
	if (ok && Z_TYPE_P(src) == IS_ARRAY && !Z_REFCOUNTED_P(src) && fh_twin_is_eligible(dst)) {
		fh_twin_add(src, dst);
	}
	if (silent && !before && EG(exception) && !zend_is_unwind_exit(EG(exception))) {
		zend_clear_exception();
	}
	return ok;
}
/* }}} */

/* {{{ load */
typedef struct {
	fh_graph *graph;
	zend_object **objects; /* by node index, one reference each */
	fh_plain **delayed;    /* __unserialize()/__wakeup() in completion order */
	uint32_t delayed_count;
} fh_load;

static bool fh_load_value(fh_load *ctx, zval *dst, const zval *src);

/* The reader may have a smaller stack than the writer. */
static zend_never_inline ZEND_COLD bool fh_load_too_deep(zval *dst) {
	ZVAL_NULL(dst);
	if (!EG(exception)) {
		zend_throw_exception(spl_ce_RuntimeException, "fhreads cannot load the value: nesting is too deep", 0);
	}
	return false;
}

/* Shared arrays are complete and never change, so the table can be copied as it
 * is; only what is counted needs a copy of its own. */
static bool fh_load_flat(zval *dst, const HashTable *src, const HashTable *prev, const HashTable *prev_copy) {
	if (UNEXPECTED(fh_stack_exhausted())) {
		return fh_load_too_deep(dst);
	}

	HashTable *ht = emalloc(sizeof(HashTable));
	bool ok = true;
	/* all but the reference count, which others change meanwhile */
	memcpy(&ht->u, &src->u, sizeof(HashTable) - offsetof(HashTable, u));
	GC_SET_REFCOUNT(ht, 1);
	GC_TYPE_INFO(ht) = GC_ARRAY;
	FH_HT_CONTENT(ht) &= ~FH_HT_FLAT;
	ht->pDestructor = ZVAL_PTR_DTOR;
	ZVAL_ARR(dst, ht);
	if (!HT_IS_INITIALIZED(src)) {
		return true;
	}

	if (HT_IS_PACKED(src)) {
		HT_SET_DATA_ADDR(ht, emalloc(HT_PACKED_SIZE(ht)));
		memcpy(HT_GET_DATA_ADDR(ht), HT_GET_DATA_ADDR(src), HT_PACKED_USED_SIZE(src));
	} else {
		HT_SET_DATA_ADDR(ht, emalloc(HT_SIZE(ht)));
		memcpy(HT_GET_DATA_ADDR(ht), HT_GET_DATA_ADDR(src), HT_USED_SIZE(src));
		if (!HT_HAS_STATIC_KEYS_ONLY(src)) {
			for (uint32_t i = 0; i < ht->nNumUsed; i++) {
				zend_string *key = ht->arData[i].key;
				if (key) {
					ht->arData[i].key = fh_same_key(prev, i, key)
						? zend_string_copy(prev_copy->arData[i].key) : fh_string_load(key);
				}
			}
		}
	}
	if (FH_HT_CONTENT(ht) != FH_HT_SCALAR) {
		const HashTable *row = NULL, *row_copy = NULL;
		zval *item;
		ZEND_HASH_FOREACH_VAL(ht, item) {
			if (!Z_REFCOUNTED_P(item)) {
				continue;
			}
			if (Z_TYPE_P(item) == IS_STRING) {
				ZVAL_STR(item, fh_string_load(Z_STR_P(item)));
			} else {
				const HashTable *shared = Z_ARRVAL_P(item);
				if (EXPECTED(fh_load_flat(item, shared, row, row_copy))) {
					row = fh_flat_row(shared);
					row_copy = Z_ARRVAL_P(item);
				} else {
					ok = false; /* goes on, nothing may refer to src afterwards */
				}
			}
		} ZEND_HASH_FOREACH_END();
	}
	return ok;
}

static bool fh_load_array(fh_load *ctx, zval *dst, const HashTable *src) {
	uint32_t count = zend_hash_num_elements(src);
	bool ok = true;
	zval *item;

	if (count == 0 && src->nNextFreeElement <= 0) {
		ZVAL_EMPTY_ARRAY(dst);
		return true;
	}
	if (EXPECTED(FH_HT_CONTENT(src) & FH_HT_FLAT)) {
		return fh_load_flat(dst, src, NULL, NULL);
	}
	if (UNEXPECTED(fh_stack_exhausted())) {
		return fh_load_too_deep(dst);
	}

	HashTable *ht = zend_new_array(count);
	ZVAL_ARR(dst, ht);
	if (HT_IS_PACKED(src) && HT_IS_WITHOUT_HOLES(src) && count) {
		zend_hash_real_init_packed(ht);
		if (FH_HT_CONTENT(src) == FH_HT_SCALAR) {
			memcpy(ht->arPacked, src->arPacked, count * sizeof(zval));
			ht->nNumUsed = ht->nNumOfElements = count;
		} else {
			ZEND_HASH_FILL_PACKED(ht) {
				ZEND_HASH_PACKED_FOREACH_VAL(src, item) {
					if (!fh_load_value(ctx, __fill_val, item)) {
						ok = false;
					}
					ZEND_HASH_FILL_NEXT();
					if (!ok) {
						break;
					}
				} ZEND_HASH_FOREACH_END();
			} ZEND_HASH_FILL_END();
		}
	} else {
		zend_string *key;
		zend_ulong h;
		zval value;
		if (!HT_IS_PACKED(src)) {
			zend_hash_real_init_mixed(ht);
		}
		ZEND_HASH_FOREACH_KEY_VAL(src, h, key, item) {
			ok = fh_load_value(ctx, &value, item);
			if (key) {
				key = fh_string_load(key);
				zend_hash_add_new(ht, key, &value);
				zend_string_release(key);
			} else {
				zend_hash_index_add_new(ht, h, &value);
			}
			if (!ok) {
				break;
			}
		} ZEND_HASH_FOREACH_END();
	}
	ht->nNextFreeElement = src->nNextFreeElement;
	FH_HT_CONTENT(ht) = FH_HT_CONTENT(src);
	return ok;
}

static bool fh_load_closure(fh_load *ctx, fh_plain *node, zval *dst) {
	zend_class_entry *scope = NULL, *called_scope = NULL;
	zend_object *this_obj = NULL;
	zend_function *func = NULL;
	zval object;

	if (node->cls && !(scope = fh_class_resolve(node->cls))) {
		return false;
	}
	if (node->called_scope && !(called_scope = fh_class_resolve(node->called_scope))) {
		return false;
	}
	if (node->function) {
		zend_string *name = fh_string_load(node->function);
		zend_string *lc_name = zend_string_tolower(name);
		func = zend_hash_find_ptr(scope ? &scope->function_table : EG(function_table), lc_name);
		zend_string_release(lc_name);
		zend_string_release(name);
	}
	bool named = func != NULL;
	if (!func && node->snapshot) {
		func = fh_snapshot_load_function(node->snapshot);
	}
	if (!func) {
		zend_throw_exception_ex(spl_ce_RuntimeException, 0, "fhreads cannot restore the closure of %s()",
			node->function ? ZSTR_VAL(node->function) : "{closure}");
		return false;
	}
	if (!Z_ISUNDEF(node->this_val)) {
		if (!fh_load_value(ctx, &object, &node->this_val)) {
			zval_ptr_dtor(&object);
			return false;
		}
		this_obj = Z_OBJ(object);
		if (ctx->objects[node->index]) {
			/* $this contained this very closure */
			ZVAL_OBJ_COPY(dst, ctx->objects[node->index]);
			OBJ_RELEASE(this_obj);
			return true;
		}
	}

	if (named) {
		zend_create_fake_closure(dst, func, scope, called_scope, this_obj);
	} else {
		zend_create_closure(dst, func, scope, called_scope, this_obj);
	}
	if (this_obj) {
		OBJ_RELEASE(this_obj);
	}
	ctx->objects[node->index] = Z_OBJ_P(dst);
	GC_ADDREF(Z_OBJ_P(dst));

	if (!named && Z_TYPE(node->data) == IS_ARRAY) {
		HashTable *vars = ZEND_MAP_PTR_GET(((fh_zend_closure *) Z_OBJ_P(dst))->func.op_array.static_variables_ptr);
		zend_string *key;
		zval *var, value;
		ZEND_HASH_FOREACH_STR_KEY_VAL(Z_ARRVAL(node->data), key, var) {
			zval *slot = vars ? zend_hash_find(vars, key) : NULL;
			if (!slot) {
				continue;
			}
			bool ok = fh_load_value(ctx, &value, var);
			zval_ptr_dtor(slot);
			ZVAL_COPY_VALUE(slot, &value);
			if (!ok) {
				return false;
			}
		} ZEND_HASH_FOREACH_END();
	}
	return true;
}

/* A class of the same name that this thread has loaded itself may have more. */
static bool fh_node_declares(const fh_plain *node, const zend_property_info *info) {
	const fh_snapshot *snapshot = atomic_load_explicit(&node->cls->snapshot, memory_order_acquire);
	const char *class_name, *name;
	size_t len;
	if (!snapshot || zend_unmangle_property_name_ex(info->name, &class_name, &name, &len) != SUCCESS) {
		return true;
	}
	return zend_hash_str_exists(&fh_snapshot_ce(snapshot)->properties_info, name, len);
}

static bool fh_load_properties(fh_load *ctx, fh_plain *node, zend_object *obj) {
	zend_class_entry *ce = obj->ce;
	HashTable *data = Z_ARRVAL(node->data);
	uint32_t found = 0;
	zval value;

	for (int i = 0; i < ce->default_properties_count; i++) {
		zend_property_info *info = ce->properties_info_table[i];
		zval *slot = &obj->properties_table[i];
		if (!info) {
			continue;
		}
		zval *member = zend_hash_find(data, info->name);
		if (member) {
			found++;
			bool ok = fh_load_value(ctx, &value, member);
			zval_ptr_dtor(slot);
			ZVAL_COPY_VALUE(slot, &value);
			Z_PROP_FLAG_P(slot) = 0;
			if (!ok) {
				return false;
			}
		} else if (!node->partial && !Z_ISUNDEF_P(slot) && fh_node_declares(node, info)) {
			zval_ptr_dtor(slot);
			ZVAL_UNDEF(slot);
			Z_PROP_FLAG_P(slot) = 0;
		}
	}
	if (found < zend_hash_num_elements(data)) {
		HashTable *props = zend_std_get_properties(obj);
		zend_string *key;
		zend_ulong h;
		zval *member;
		ZEND_HASH_FOREACH_KEY_VAL(data, h, key, member) {
			if (key) {
				if (zend_hash_exists(props, key)) {
					continue;
				}
				bool ok = fh_load_value(ctx, &value, member);
				key = fh_string_load(key);
				zend_hash_update(props, key, &value);
				zend_string_release(key);
				if (!ok) {
					return false;
				}
			} else {
				bool ok = fh_load_value(ctx, &value, member);
				zend_hash_index_update(props, h, &value);
				if (!ok) {
					return false;
				}
			}
		} ZEND_HASH_FOREACH_END();
	}
	return true;
}

static bool fh_load_node(fh_load *ctx, fh_plain *node, zval *dst) {
	if (ctx->objects[node->index]) {
		ZVAL_OBJ_COPY(dst, ctx->objects[node->index]);
		return true;
	}
	if (UNEXPECTED(fh_stack_exhausted())) {
		return fh_load_too_deep(dst);
	}
	ZVAL_NULL(dst);
	if (node->type == FH_PLAIN_CLOSURE) {
		return fh_load_closure(ctx, node, dst);
	}

	zend_class_entry *ce = fh_class_resolve(node->cls);
	if (!ce) {
		return false;
	}
	if (node->type == FH_PLAIN_SERIALIZABLE) {
		if (!ce->unserialize || ce->unserialize(dst, ce, (unsigned char *) Z_STRVAL(node->data), Z_STRLEN(node->data), NULL) != SUCCESS) {
			if (!EG(exception)) {
				zend_throw_exception_ex(spl_ce_RuntimeException, 0, "fhreads cannot restore an instance of %s", ZSTR_VAL(ce->name));
			}
			return false;
		}
		ctx->objects[node->index] = Z_OBJ_P(dst);
		GC_ADDREF(Z_OBJ_P(dst));
		return true;
	}

	if (object_init_ex(dst, ce) != SUCCESS) {
		ZVAL_NULL(dst);
		return false;
	}
	zend_object *obj = Z_OBJ_P(dst);
	ctx->objects[node->index] = obj;
	GC_ADDREF(obj);

	bool ok = true;
	if (node->type == FH_PLAIN_PROPERTIES || !ce->__unserialize) {
		ok = fh_load_properties(ctx, node, obj);
	} else {
		/* Create the inner objects first, like unserialize() does. */
		zval *item, tmp;
		ZEND_HASH_FOREACH_VAL(Z_ARRVAL(node->data), item) {
			if (Z_TYPE_P(item) == FH_T_PLAIN || Z_TYPE_P(item) == IS_ARRAY) {
				ok = fh_load_value(ctx, &tmp, item);
				zval_ptr_dtor(&tmp);
				if (!ok) {
					break;
				}
			}
		} ZEND_HASH_FOREACH_END();
	}
	if (node->wakeup || node->type == FH_PLAIN_MAGIC) {
		ctx->delayed[ctx->delayed_count++] = node;
	}
	return ok;
}

static bool fh_load_graph(zval *dst, fh_graph *graph) {
	fh_load ctx = { .graph = graph, .delayed_count = 0 };
	ALLOCA_FLAG(use_heap)
	ctx.objects = do_alloca(graph->count * 2 * sizeof(void *), use_heap);
	memset(ctx.objects, 0, graph->count * sizeof(void *));
	ctx.delayed = (fh_plain **) ctx.objects + graph->count;

	bool ok = fh_load_value(&ctx, dst, &graph->root);
	for (uint32_t i = 0; i < ctx.delayed_count; i++) {
		fh_plain *node = ctx.delayed[i];
		zend_object *obj = ctx.objects[node->index];
		if (!ok) {
			GC_ADD_FLAGS(obj, IS_OBJ_DESTRUCTOR_CALLED);
		} else if (node->type == FH_PLAIN_MAGIC && obj->ce->__unserialize) {
			zval data;
			ok = fh_load_value(&ctx, &data, &node->data);
			if (ok) {
				zend_call_known_instance_method_with_1_params(obj->ce->__unserialize, obj, NULL, &data);
				ok = !EG(exception);
			}
			zval_ptr_dtor(&data);
		} else if (node->wakeup) {
			zend_function *wakeup = zend_hash_find_ptr(&obj->ce->function_table, ZSTR_KNOWN(ZEND_STR_WAKEUP));
			if (wakeup) {
				zend_call_known_instance_method_with_0_params(wakeup, obj, NULL);
				ok = !EG(exception);
			}
		}
	}
	for (uint32_t i = 0; i < graph->count; i++) {
		if (ctx.objects[i]) {
			OBJ_RELEASE(ctx.objects[i]);
		}
	}
	free_alloca(ctx.objects, use_heap);
	return ok;
}

static bool fh_load_enum(zval *dst, fh_enum *box) {
	zend_class_entry *ce = fh_class_resolve(box->cls);
	if (!ce) {
		return false;
	}
	const zend_class_constant *constant = zend_hash_find_ptr(CE_CONSTANTS_TABLE(ce), box->name);
	if (!(ce->ce_flags & ZEND_ACC_ENUM) || !constant || !(ZEND_CLASS_CONST_FLAGS(constant) & ZEND_CLASS_CONST_IS_CASE)) {
		zend_throw_exception_ex(spl_ce_RuntimeException, 0, "fhreads cannot find the case %s::%s",
			ZSTR_VAL(ce->name), ZSTR_VAL(box->name));
		return false;
	}
	ZVAL_OBJ_COPY(dst, zend_enum_get_case(ce, box->name));
	return true;
}

static bool fh_load_stream(zval *dst, fh_stream *box) {
	zval *known = zend_hash_index_find(&FHG(streams), box->id);
	if (known) {
		zval *res = zend_hash_index_find(&EG(regular_list), Z_LVAL_P(known));
		if (res && Z_RES_TYPE_P(res) >= 0) {
			ZVAL_COPY(dst, res);
			return true;
		}
	}

	php_stream *stream = NULL;
	php_stream_context *context = NULL;
	zval options;
	if (Z_TYPE(box->options) == IS_ARRAY && fh_value_load(&options, &box->options)) {
		context = php_stream_context_alloc();
		zval_ptr_dtor(&context->options);
		ZVAL_COPY_VALUE(&context->options, &options);
	}
	int fd = fh_dup_fd(box->fd);
	if (fd >= 0) {
		if (!box->socket) {
			stream = php_stream_fopen_from_fd(fd, box->mode, NULL);
		} else if (!box->transport[0]) {
			stream = php_stream_sock_open_from_socket(fd, NULL);
		} else {
			php_stream_transport_factory factory = zend_hash_str_find_ptr(php_stream_xport_get_hash(), box->transport, strlen(box->transport));
			if (factory) {
				struct timeval timeout = { .tv_sec = FG(default_socket_timeout) };
				stream = factory(box->transport, strlen(box->transport), "", 0, NULL, 0, STREAM_XPORT_CLIENT, &timeout, context STREAMS_CC);
				if (stream) {
					((php_netstream_data_t *) stream->abstract)->socket = fd;
				}
			}
		}
		if (!stream) {
			close(fd);
		}
	}
	if (!stream) {
		if (!EG(exception)) {
			zend_throw_exception_ex(spl_ce_RuntimeException, 0, "fhreads cannot restore the stream: %s", strerror(errno));
		}
		if (context) {
			zend_list_delete(context->res);
		}
		return false;
	}
	if (box->socket) {
		php_netstream_data_t *sock = (php_netstream_data_t *) stream->abstract;
		sock->is_blocked = box->blocked;
		sock->timeout = box->timeout;
	}
	if (context) {
		php_stream_context_set(stream, context);
		/* the stream holds its own reference */
		zend_list_delete(context->res);
	}
	zval handle;
	ZVAL_LONG(&handle, stream->res->handle);
	zend_hash_index_update(&FHG(streams), box->id, &handle);
	php_stream_to_zval(stream, dst);
	return true;
}

static bool fh_load_socket(zval *dst, fh_socket *box) {
#ifdef FH_HAVE_SOCKETS
	zend_class_entry *ce = zend_hash_str_find_ptr(EG(class_table), ZEND_STRL("socket"));
	int fd = fh_dup_fd(box->fd);
	if (ce && fd >= 0) {
		object_init_ex(dst, ce);
		php_socket *socket = (php_socket *) ((char *) Z_OBJ_P(dst) - offsetof(php_socket, std));
		socket->bsd_socket = fd;
		socket->type = box->type;
		socket->error = box->error;
		socket->blocking = box->blocking;
		return true;
	}
	if (fd >= 0) {
		close(fd);
	}
#endif
	zend_throw_exception(spl_ce_RuntimeException, "fhreads cannot restore the Socket", 0);
	return false;
}

static bool fh_load_value(fh_load *ctx, zval *dst, const zval *src) {
	switch (Z_TYPE_P(src)) {
		case IS_UNDEF:
			ZVAL_NULL(dst);
			return true;
		case IS_STRING:
			ZVAL_STR(dst, fh_string_load(Z_STR_P(src)));
			return true;
		case IS_ARRAY:
			return fh_load_array(ctx, dst, Z_ARRVAL_P(src));
		case FH_T_OBJECT: {
			zend_object *obj = fh_shared_handle(Z_PTR_P(src));
			if (!obj) {
				ZVAL_NULL(dst);
				return false;
			}
			ZVAL_OBJ(dst, obj);
			return true;
		}
		case FH_T_PLAIN:
			return fh_load_node(ctx, Z_PTR_P(src), dst);
		case FH_T_BOX: {
			fh_box *box = Z_PTR_P(src);
			ZVAL_NULL(dst);
			switch (box->kind) {
				case FH_BOX_GRAPH:  return fh_load_graph(dst, (fh_graph *) box);
				case FH_BOX_ENUM:   return fh_load_enum(dst, (fh_enum *) box);
				case FH_BOX_STREAM: return fh_load_stream(dst, (fh_stream *) box);
				case FH_BOX_SOCKET: return fh_load_socket(dst, (fh_socket *) box);
			}
			return false;
		}
		default:
			ZVAL_COPY_VALUE(dst, src);
			return true;
	}
}

bool fh_array_is_data(const HashTable *ht) {
	return FH_HT_CONTENT(ht) != FH_HT_ANY;
}

bool fh_value_load(zval *dst, const zval *src) {
	bool eligible = fh_twin_is_eligible(src);
	if (eligible) {
		fh_twin_check();
		if (fh_is_only_reference(src)) {
			eligible = false; /* taken out of an object, it cannot be loaded again */
		} else if (fh_twin_load(dst, src)) {
			return true;
		}
	}
	if (UNEXPECTED(FHG(twin_space) > FH_TWIN_FEW)) {
		if (eligible) {
			fh_twin_make_room(fh_twin_size(src)); /* before there is one more */
		} else {
			fh_twin_check();
		}
	}
	bool ok = fh_load_value(NULL, dst, src);
	if (eligible && ok && fh_loaded_before(src)) {
		fh_twin_add(dst, src);
	}
	if (UNEXPECTED(!ok)) {
		zval_ptr_dtor(dst);
		ZVAL_NULL(dst);
	}
	return ok;
}
/* }}} */
