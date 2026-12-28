/*
 * Transfer of user code between threads.
 *
 * One structural copier serves three routes:
 *
 *   creator's heap -> new thread     fh_context_inherit()
 *   own heap       -> snapshot       fh_snapshot_class(), fh_snapshot_function()
 *   snapshot       -> own heap       fh_snapshot_declare_class(), .._load_function()
 *
 * Without OPcache the first route is only the fallback: see "image" below.
 *
 * The source is only ever read: no reference count, hash or runtime cache of it
 * changes. Everything OPcache keeps in shared memory is used in place.
 *
 * Copied classes and functions imitate what OPcache hands to the engine: bodies,
 * strings, constant arrays and ASTs sit in an arena (the request's CG(arena) or
 * the snapshot) and are never freed one by one. The engine leaves them alone
 * because strings are marked interned, arrays and ASTs immutable, op_arrays have
 * a reference count that never drops to zero, and classes carry ZEND_ACC_CACHED.
 * What destroy_zend_class() frees regardless of that is allocated with emalloc().
 *
 * "Owned" mode is the exception: values and the functions behind loaded closures
 * are ordinary reference counted data, so that they can go away before the
 * request does.
 */
#include "../php_fhreads.h"

#include "SAPI.h"
#include "php_streams.h"
#include "zend_arena.h"
#include "zend_ast.h"
#include "zend_attributes.h"
#include "zend_constants.h"
#include "zend_extensions.h"
#include "zend_inheritance.h"
#include "zend_ini.h"
#include "zend_map_ptr.h"
#include "zend_partial.h"

/* Marks immutable arrays and ASTs made by this file: unlike those of OPcache they
 * live in one thread's arena (or a snapshot) and must not be shared any further. */
#define FH_GC_LOCAL GC_PERSISTENT_LOCAL

/* Reference count of op_arrays in an arena. */
#define FH_IMMORTAL 0x40000000u

/* Loaded closures and snapshots remembered per request before starting over. */
#define FH_CACHE_LIMIT 2048

#define FH_KEY_PREFIX "\0fhreads:"

/* {{{ pointer map */
typedef struct { const void *from; void *to; } fh_pair;
typedef struct { fh_pair *slots; uint32_t mask, used; } fh_map;

static zend_always_inline uint32_t fh_hash_ptr(const void *p) {
	uint64_t h = (uint64_t) (uintptr_t) p * UINT64_C(0x9E3779B97F4A7C15);
	return (uint32_t) (h >> 32);
}

static void *fh_map_get(const fh_map *map, const void *from) {
	if (!map->slots) {
		return NULL;
	}
	for (uint32_t i = fh_hash_ptr(from);; i++) {
		const fh_pair *slot = &map->slots[i & map->mask];
		if (slot->from == from) {
			return slot->to;
		}
		if (!slot->from) {
			return NULL;
		}
	}
}

static void fh_map_put(fh_map *map, const void *from, void *to) {
	if (!map->slots || map->used * 4 >= map->mask * 3) {
		fh_map old = *map;
		uint32_t size = old.slots ? (old.mask + 1) * 4 : 256;
		map->slots = ecalloc(size, sizeof(fh_pair));
		map->mask = size - 1;
		map->used = 0;
		if (old.slots) {
			for (uint32_t i = 0; i <= old.mask; i++) {
				if (old.slots[i].from) {
					fh_map_put(map, old.slots[i].from, old.slots[i].to);
				}
			}
			efree(old.slots);
		}
	}
	uint32_t i = fh_hash_ptr(from);
	while (map->slots[i & map->mask].from) {
		if (map->slots[i & map->mask].from == from) {
			map->slots[i & map->mask].to = to;
			return;
		}
		i++;
	}
	map->slots[i & map->mask].from = from;
	map->slots[i & map->mask].to = to;
	map->used++;
}
/* }}} */

/* {{{ snapshots */
typedef struct _fh_chunk {
	struct _fh_chunk *next;
	char *ptr, *end;
} fh_chunk;

typedef struct {
	zend_string *key;     /* in the class table */
	zend_class_entry *ce;
	uint32_t flags;       /* of ce when it was listed */
	bool alias;
	bool own_key;         /* key was allocated by fh_list_add_class() */
} fh_entry;

typedef struct { zend_string *key; zend_function *fn; } fh_named;

typedef struct { fh_entry *data; uint32_t count, size; } fh_list;

struct _fh_snapshot {
	atomic_uint refs;
	fh_chunk *chunks;
	size_t map_ptr_last;
	fh_entry *classes;
	uint32_t count;
	uint32_t main;           /* index of the class it was made for */
	zend_op_array *function;
	fh_named *functions;     /* images only */
	uint32_t function_count;
	size_t map_ptr_first;    /* images use map_ptr_first .. map_ptr_last - 1 */
	struct _fh_value *values;        /* state of the classes, see fh_statics */
	uint32_t value_count, shared_count;
	struct _fh_statics *statics;     /* guarded by fh_statics_lock */
};

static fh_snapshot *fh_snapshot_new(void) {
	fh_snapshot *snap = pecalloc(1, sizeof(*snap), 1);
	atomic_init(&snap->refs, 1);
	snap->map_ptr_last = CG(map_ptr_last);
	return snap;
}

static void *fh_snapshot_alloc(fh_snapshot *snap, size_t size) {
	fh_chunk *chunk = snap->chunks;
	size = ZEND_MM_ALIGNED_SIZE_EX(size, 16);
	if (!chunk || (size_t) (chunk->end - chunk->ptr) < size) {
		size_t head = ZEND_MM_ALIGNED_SIZE_EX(sizeof(fh_chunk), 16);
		size_t room = chunk ? 32 * 1024 : 4 * 1024;
		room = MAX(room, size);
		chunk = pemalloc(head + room, 1);
		chunk->ptr = (char *) chunk + head;
		chunk->end = chunk->ptr + room;
		chunk->next = snap->chunks;
		snap->chunks = chunk;
	}
	void *p = chunk->ptr;
	chunk->ptr += size;
	return p;
}

void fh_snapshot_free(fh_snapshot *snap) {
	if (atomic_fetch_sub_explicit(&snap->refs, 1, memory_order_acq_rel) != 1) {
		return;
	}
	for (fh_chunk *chunk = snap->chunks, *next; chunk; chunk = next) {
		next = chunk->next;
		free(chunk);
	}
	free(snap);
}

static zend_always_inline fh_snapshot *fh_snapshot_addref(fh_snapshot *snap) {
	atomic_fetch_add_explicit(&snap->refs, 1, memory_order_relaxed);
	return snap;
}
/* }}} */

/* {{{ copier: context and memory */
typedef struct _fh_image fh_image;

typedef struct {
	fh_snapshot *snap;     /* target; NULL for the calling thread */
	bool shared;           /* the target is an image */
	const fh_image *image; /* what the creator's classes have become already */
	bool owned;            /* see top of file */
	bool comments;
	bool ce_cache;         /* class name strings may get a CE cache slot */
	bool strict;           /* fail on a different class of the same name */
	bool known;            /* the thread may have some of the classes already */
	bool mixed;            /* map has classes of shared memory, see fh_relink_shared() */
	zend_arena *src_arena; /* set if OPcache may have put scripts there */
	zend_arena *tmp;
	fh_map map;            /* source -> target, for everything shared */
	fh_list extra;         /* dependencies missing in the source's class table */
} fh_copier;

static void fh_copier_init(fh_copier *ctx, fh_snapshot *target) {
	memset(ctx, 0, sizeof(*ctx));
	ctx->snap = target;
	ctx->comments = true;
	/* With OPcache slots of the map_ptr table belong to shared memory. */
	ctx->ce_cache = !target && !zend_inheritance_cache_get;
}

static void fh_list_free(fh_list *list) {
	for (uint32_t i = 0; i < list->count; i++) {
		if (list->data[i].own_key) {
			free(list->data[i].key);
		}
	}
	free(list->data);
	memset(list, 0, sizeof(*list));
}

static void fh_copier_destroy(fh_copier *ctx) {
	if (ctx->map.slots) {
		efree(ctx->map.slots);
	}
	if (ctx->tmp) {
		zend_arena_destroy(ctx->tmp);
	}
	fh_list_free(&ctx->extra);
}

/* With opcache.file_cache scripts may live in the arena of the thread that loaded
 * them although they look like shared memory. */
static zend_arena *fh_script_arena(void) {
	const char *dir = zend_ini_string_literal("opcache.file_cache");
	return dir && *dir ? CG(arena) : NULL;
}

/* Memory that is never freed individually. */
static zend_always_inline void *fh_bump(fh_copier *ctx, size_t size) {
	return ctx->snap ? fh_snapshot_alloc(ctx->snap, size) : zend_arena_alloc(&CG(arena), size);
}

/* Memory the engine frees with the function or value it belongs to. */
static zend_always_inline void *fh_part(fh_copier *ctx, size_t size) {
	return ctx->owned ? emalloc(size) : fh_bump(ctx, size);
}

/* Memory the engine frees together with the class, whatever its flags. */
static zend_always_inline void *fh_class_part(fh_copier *ctx, size_t size) {
	return ctx->snap ? fh_snapshot_alloc(ctx->snap, size) : emalloc(size);
}

static void *fh_part_dup(fh_copier *ctx, const void *src, size_t size) {
	return src ? memcpy(fh_part(ctx, size), src, size) : NULL;
}

static zend_always_inline bool fh_in_script_arena(const fh_copier *ctx, const void *p) {
	return UNEXPECTED(ctx->src_arena) && zend_arena_contains(ctx->src_arena, (void *) p);
}

/* Immutable data that outlives all threads. */
static zend_always_inline bool fh_is_static(const fh_copier *ctx, const zend_refcounted_h *gc) {
	uint32_t flags = zval_gc_flags(gc->u.type_info);
	return (flags & GC_IMMUTABLE) && !(flags & FH_GC_LOCAL) && !fh_in_script_arena(ctx, gc);
}

static zend_always_inline void fh_set_gc(const fh_copier *ctx, zend_refcounted_h *gc, uint32_t type) {
	if (ctx->owned) {
		gc->refcount = 1;
		gc->u.type_info = type;
	} else {
		gc->refcount = 2;
		gc->u.type_info = type | ((GC_IMMUTABLE | GC_NOT_COLLECTABLE | FH_GC_LOCAL) << GC_FLAGS_SHIFT);
	}
}

/* Is it worth remembering where the copy of this value is? */
static zend_always_inline bool fh_is_multi(const zend_refcounted_h *gc) {
	return gc->refcount > 1 || (zval_gc_flags(gc->u.type_info) & GC_IMMUTABLE);
}
/* }}} */

/* Images: a slot of the map_ptr table that every thread using the image has for
 * itself. This is how zend_map_ptr_new() numbers them. */
static zend_always_inline void *fh_image_slot(fh_copier *ctx) {
	return (void *) (uintptr_t) (ctx->snap->map_ptr_last++ * sizeof(void *) + 1);
}

static zend_function *fh_copy_function(fh_copier *ctx, const zend_function *src);
static void fh_copy_zval(fh_copier *ctx, zval *z);

/* {{{ copier: strings, types, tables */
static zend_string *fh_copy_string(fh_copier *ctx, zend_string *src) {
	zend_string *dst;

	if (!src || (GC_FLAGS(src) & IS_STR_PERMANENT)) {
		return src;
	}
	bool multi = fh_is_multi(&src->gc);
	if (multi && (dst = fh_map_get(&ctx->map, src))) {
		if (!ZSTR_IS_INTERNED(dst)) {
			GC_ADDREF(dst);
		}
		return dst;
	}

	if (ctx->owned) {
		dst = zend_string_init(ZSTR_VAL(src), ZSTR_LEN(src), 0);
		ZSTR_H(dst) = ZSTR_H(src);
	} else {
		dst = fh_bump(ctx, _ZSTR_STRUCT_SIZE(ZSTR_LEN(src)));
		GC_SET_REFCOUNT(dst, 1);
		GC_TYPE_INFO(dst) = GC_STRING | (IS_STR_INTERNED << GC_FLAGS_SHIFT);
		ZSTR_H(dst) = ZSTR_H(src);
		ZSTR_LEN(dst) = ZSTR_LEN(src);
		memcpy(ZSTR_VAL(dst), ZSTR_VAL(src), ZSTR_LEN(src) + 1);
		/* Snapshots are read concurrently, so nothing may be left to compute. */
		zend_string_hash_val(dst);
	}
	if (ZSTR_IS_VALID_UTF8(src)) {
		GC_ADD_FLAGS(dst, IS_STR_VALID_UTF8);
	}
	if (multi) {
		fh_map_put(&ctx->map, src, dst);
	}
	return dst;
}

static zend_always_inline zend_string *fh_copy_comment(fh_copier *ctx, zend_string *src) {
	return ctx->comments ? fh_copy_string(ctx, src) : NULL;
}

/* Name of a class, as used by types and class entries. */
static zend_string *fh_copy_class_name(fh_copier *ctx, zend_string *src) {
	zend_string *dst = fh_copy_string(ctx, src);
	if (ctx->ce_cache && dst && ZSTR_IS_INTERNED(dst)) {
		zend_alloc_ce_cache(dst);
	} else if (ctx->shared && !(GC_FLAGS(dst) & IS_STR_PERMANENT) && !ZSTR_HAS_CE_CACHE(dst)
	 && !zend_string_equals_ci(dst, ZSTR_KNOWN(ZEND_STR_SELF)) && !zend_string_equals_ci(dst, ZSTR_KNOWN(ZEND_STR_PARENT))) {
		GC_SET_REFCOUNT(dst, (uint32_t) (uintptr_t) fh_image_slot(ctx));
		GC_ADD_FLAGS(dst, IS_STR_CLASS_NAME_MAP_PTR);
	}
	return dst;
}

static void fh_copy_type(fh_copier *ctx, zend_type *type) {
	if (ZEND_TYPE_HAS_LIST(*type)) {
		const zend_type_list *src = ZEND_TYPE_LIST(*type);
		size_t size = ZEND_TYPE_LIST_SIZE(src->num_types);
		zend_type_list *dst = memcpy(fh_bump(ctx, size), src, size);
		zend_type *member;
		ZEND_TYPE_SET_PTR(*type, dst);
		ZEND_TYPE_FULL_MASK(*type) |= _ZEND_TYPE_ARENA_BIT;
		ZEND_TYPE_LIST_FOREACH_MUTABLE(dst, member) {
			fh_copy_type(ctx, member);
		} ZEND_TYPE_LIST_FOREACH_END();
	} else if (ZEND_TYPE_HAS_NAME(*type)) {
		ZEND_TYPE_SET_PTR(*type, fh_copy_class_name(ctx, ZEND_TYPE_NAME(*type)));
	}
}

/* Copies the bucket storage of src and translates the keys. The values are still
 * those of the source. Positions are preserved: static variables rely on them. */
static void fh_copy_table(fh_copier *ctx, HashTable *dst, const HashTable *src, dtor_func_t dtor, void *(*alloc)(fh_copier *, size_t)) {
	uint32_t flags = HT_FLAGS(src);

	dst->u.flags = flags & (HASH_FLAG_PACKED | HASH_FLAG_UNINITIALIZED | HASH_FLAG_STATIC_KEYS);
	dst->nTableMask = src->nTableMask;
	dst->nNumUsed = src->nNumUsed;
	dst->nNumOfElements = src->nNumOfElements;
	dst->nTableSize = src->nTableSize;
	dst->nInternalPointer = src->nInternalPointer;
	dst->nNextFreeElement = src->nNextFreeElement;
	dst->pDestructor = dtor;

	if (flags & HASH_FLAG_UNINITIALIZED) {
		dst->arData = src->arData; /* a constant of the engine */
		return;
	}
	if (flags & HASH_FLAG_PACKED) {
		void *data = alloc(ctx, HT_PACKED_SIZE(src));
		memcpy(data, HT_GET_DATA_ADDR(src), HT_PACKED_USED_SIZE(src));
		HT_SET_DATA_ADDR(dst, data);
		return;
	}
	void *data = alloc(ctx, HT_SIZE(src));
	memcpy(data, HT_GET_DATA_ADDR(src), HT_USED_SIZE(src));
	HT_SET_DATA_ADDR(dst, data);
	HT_FLAGS(dst) |= HASH_FLAG_STATIC_KEYS;
	for (Bucket *p = dst->arData, *end = p + dst->nNumUsed; p < end; p++) {
		if (Z_TYPE(p->val) != IS_UNDEF && p->key) {
			p->key = fh_copy_string(ctx, p->key);
			if (!ZSTR_IS_INTERNED(p->key)) {
				HT_FLAGS(dst) &= ~HASH_FLAG_STATIC_KEYS;
			}
		}
	}
}

static void *fh_alloc_part(fh_copier *ctx, size_t size) { return fh_part(ctx, size); }
static void *fh_alloc_class_part(fh_copier *ctx, size_t size) { return fh_class_part(ctx, size); }

static HashTable *fh_copy_array(fh_copier *ctx, const HashTable *src) {
	HashTable *dst = fh_part(ctx, sizeof(HashTable));
	zval *z;

	fh_set_gc(ctx, &dst->gc, GC_ARRAY);
	fh_copy_table(ctx, dst, src, ZVAL_PTR_DTOR, fh_alloc_part);
	ZEND_HASH_FOREACH_VAL(dst, z) {
		fh_copy_zval(ctx, z);
	} ZEND_HASH_FOREACH_END();
	return dst;
}

/* The engine's destructor for attribute tables is not exported. */
static dtor_func_t fh_attribute_dtor(void) {
	static _Atomic(dtor_func_t) cached;
	dtor_func_t dtor = atomic_load_explicit(&cached, memory_order_relaxed);
	if (!dtor) {
		HashTable *probe = NULL;
		zend_add_attribute(&probe, ZSTR_CHAR('a'), 0, 0, 0, 0);
		dtor = probe->pDestructor;
		zend_hash_release(probe);
		atomic_store_explicit(&cached, dtor, memory_order_relaxed);
	}
	return dtor;
}

static HashTable *fh_copy_attributes(fh_copier *ctx, HashTable *src) {
	HashTable *dst;
	zval *z;

	if (!src || fh_is_static(ctx, &src->gc)) {
		return src;
	}
	if (fh_is_multi(&src->gc) && (dst = fh_map_get(&ctx->map, src))) {
		if (!(GC_FLAGS(dst) & GC_IMMUTABLE)) {
			GC_ADDREF(dst);
		}
		return dst;
	}

	dst = fh_part(ctx, sizeof(HashTable));
	fh_set_gc(ctx, &dst->gc, GC_ARRAY);
	fh_copy_table(ctx, dst, src, ctx->owned ? fh_attribute_dtor() : NULL, fh_alloc_part);
	ZEND_HASH_FOREACH_VAL(dst, z) {
		const zend_attribute *from = Z_PTR_P(z);
		zend_attribute *attr = fh_part_dup(ctx, from, ZEND_ATTRIBUTE_SIZE(from->argc));
		attr->name = fh_copy_string(ctx, attr->name);
		attr->lcname = fh_copy_string(ctx, attr->lcname);
		attr->validation_error = fh_copy_string(ctx, attr->validation_error);
		for (uint32_t i = 0; i < attr->argc; i++) {
			attr->args[i].name = fh_copy_string(ctx, attr->args[i].name);
			fh_copy_zval(ctx, &attr->args[i].value);
		}
		Z_PTR_P(z) = attr;
	} ZEND_HASH_FOREACH_END();
	if (fh_is_multi(&src->gc)) {
		fh_map_put(&ctx->map, src, dst);
	}
	return dst;
}
/* }}} */

/* {{{ copier: constant expressions */
static size_t fh_ast_bytes(const zend_ast *ast) {
	zend_ast *node = (zend_ast *) ast;
	size_t size;

	if (!ast) {
		return 0;
	}
	if (ast->kind == ZEND_AST_ZVAL || ast->kind == ZEND_AST_CONSTANT) {
		return sizeof(zend_ast_zval);
	}
	if (ast->kind == ZEND_AST_OP_ARRAY) {
		return sizeof(zend_ast_op_array);
	}
	if (ast->kind == ZEND_AST_CALLABLE_CONVERT) {
		return sizeof(zend_ast_fcc) + fh_ast_bytes(((const zend_ast_fcc *) ast)->args);
	}
	if (zend_ast_is_list(node)) {
		const zend_ast_list *list = (const zend_ast_list *) ast;
		size = offsetof(zend_ast_list, child) + sizeof(zend_ast *) * list->children;
		for (uint32_t i = 0; i < list->children; i++) {
			size += fh_ast_bytes(list->child[i]);
		}
		return size;
	}
	uint32_t children = zend_ast_get_num_children(node);
	size = offsetof(zend_ast, child) + sizeof(zend_ast *) * children;
	for (uint32_t i = 0; i < children; i++) {
		size += fh_ast_bytes(ast->child[i]);
	}
	return ZEND_MM_ALIGNED_SIZE_EX(size, 8);
}

static zend_ast *fh_copy_ast_node(fh_copier *ctx, const zend_ast *ast, char **buf) {
	zend_ast *node = (zend_ast *) ast, *dst = (zend_ast *) *buf;

	if (!ast) {
		return NULL;
	}
	if (ast->kind == ZEND_AST_ZVAL || ast->kind == ZEND_AST_CONSTANT) {
		memcpy(dst, ast, sizeof(zend_ast_zval));
		*buf += sizeof(zend_ast_zval);
		fh_copy_zval(ctx, &((zend_ast_zval *) dst)->val);
	} else if (ast->kind == ZEND_AST_OP_ARRAY) {
		zend_ast_op_array *copy = memcpy(dst, ast, sizeof(zend_ast_op_array));
		*buf += sizeof(zend_ast_op_array);
		copy->op_array = (zend_op_array *) fh_copy_function(ctx, (const zend_function *) copy->op_array);
	} else if (ast->kind == ZEND_AST_CALLABLE_CONVERT) {
		zend_ast_fcc *copy = memcpy(dst, ast, sizeof(zend_ast_fcc));
		*buf += sizeof(zend_ast_fcc);
		copy->attr &= ~ZEND_PARTIAL_CACHEABLE_IN_SHM;
		copy->filename = fh_copy_string(ctx, copy->filename);
		copy->name = fh_copy_string(ctx, copy->name);
		ZEND_MAP_PTR_INIT(copy->fptr, ctx->shared ? fh_image_slot(ctx) : NULL);
		copy->args = fh_copy_ast_node(ctx, copy->args, buf);
	} else if (zend_ast_is_list(node)) {
		const zend_ast_list *list = (const zend_ast_list *) ast;
		zend_ast_list *copy = (zend_ast_list *) dst;
		size_t size = offsetof(zend_ast_list, child) + sizeof(zend_ast *) * list->children;
		memcpy(copy, list, size);
		*buf += size;
		for (uint32_t i = 0; i < list->children; i++) {
			copy->child[i] = fh_copy_ast_node(ctx, list->child[i], buf);
		}
	} else {
		uint32_t children = zend_ast_get_num_children(node);
		size_t size = offsetof(zend_ast, child) + sizeof(zend_ast *) * children;
		memcpy(dst, ast, size);
		*buf += ZEND_MM_ALIGNED_SIZE_EX(size, 8);
		for (uint32_t i = 0; i < children; i++) {
			dst->child[i] = fh_copy_ast_node(ctx, ast->child[i], buf);
		}
	}
	return dst;
}

static void fh_copy_ast(fh_copier *ctx, zval *z, const zend_ast *ast) {
	zend_ast_ref *ref = fh_part(ctx, sizeof(zend_ast_ref) + fh_ast_bytes(ast));
	char *buf = (char *) GC_AST(ref);

	fh_set_gc(ctx, &ref->gc, GC_CONSTANT_AST);
	fh_copy_ast_node(ctx, ast, &buf);
	Z_AST_P(z) = ref;
	Z_TYPE_INFO_P(z) = ctx->owned ? IS_CONSTANT_AST_EX : IS_CONSTANT_AST;
}

/*
 * Objects belong to their thread. Where evaluated constant expressions left enum
 * cases or closures behind, the copy gets an equivalent expression instead. The
 * nodes built here refer to the source and are copied like any other AST.
 */
static void *fh_tmp(fh_copier *ctx, size_t size) {
	if (!ctx->tmp) {
		ctx->tmp = zend_arena_create(4 * 1024);
	}
	return memset(zend_arena_alloc(&ctx->tmp, size), 0, size);
}

static zend_ast *fh_ast_zval(fh_copier *ctx, const zval *value) {
	zend_ast_zval *node = fh_tmp(ctx, sizeof(*node));
	node->kind = ZEND_AST_ZVAL;
	node->attr = ZEND_NAME_FQ;
	if (value) {
		ZVAL_COPY_VALUE(&node->val, value);
	}
	return (zend_ast *) node;
}

static zend_ast *fh_ast_string(fh_copier *ctx, zend_string *str) {
	zval z;
	ZVAL_STR(&z, str);
	return fh_ast_zval(ctx, &z);
}

static zend_ast *fh_ast_node(fh_copier *ctx, zend_ast_kind kind, zend_ast_attr attr, uint32_t children) {
	zend_ast *node = fh_tmp(ctx, offsetof(zend_ast, child) + sizeof(zend_ast *) * MAX(children, 1));
	node->kind = kind;
	node->attr = attr;
	return node;
}

static zend_ast_list *fh_ast_list(fh_copier *ctx, zend_ast_kind kind, uint32_t children) {
	zend_ast_list *list = fh_tmp(ctx, offsetof(zend_ast_list, child) + sizeof(zend_ast *) * MAX(children, 1));
	list->kind = kind;
	list->children = children;
	return list;
}

static bool fh_has_objects(const HashTable *ht) {
	zval *z;
	if (GC_FLAGS(ht) & GC_IMMUTABLE) {
		return false;
	}
	ZEND_HASH_FOREACH_VAL((HashTable *) ht, z) {
		ZVAL_DEREF(z);
		if (Z_TYPE_P(z) == IS_OBJECT || (Z_TYPE_P(z) == IS_ARRAY && fh_has_objects(Z_ARRVAL_P(z)))) {
			return true;
		}
	} ZEND_HASH_FOREACH_END();
	return false;
}

static zend_ast *fh_ast_from_closure(fh_copier *ctx, zend_object *obj) {
	zend_class_entry *called_scope;
	zend_function *fn;
	zend_object *this_ptr;
	zend_ast *call;

	if ((obj->extra_flags & OBJ_EXTRA_FLAG_PRIV_1) /* partial application: bound arguments would be lost */
	 || obj->handlers->get_closure(obj, &called_scope, &fn, &this_ptr, true) != SUCCESS
	 || this_ptr) {
		return NULL;
	}
	if (!(fn->common.fn_flags & ZEND_ACC_FAKE_CLOSURE)) {
		zend_ast_op_array *node;
		if (fn->type != ZEND_USER_FUNCTION) {
			return NULL;
		}
		node = fh_tmp(ctx, sizeof(*node));
		node->kind = ZEND_AST_OP_ARRAY;
		node->op_array = &fn->op_array;
		return (zend_ast *) node;
	}

	zend_ast_list *args = fh_ast_list(ctx, ZEND_AST_ARG_LIST, 1);
	args->child[0] = fh_ast_node(ctx, ZEND_AST_PLACEHOLDER_ARG, ZEND_PLACEHOLDER_VARIADIC, 0);
	zend_ast_fcc *fcc = fh_tmp(ctx, sizeof(*fcc));
	fcc->kind = ZEND_AST_CALLABLE_CONVERT;
	fcc->args = (zend_ast *) args;

	if (fn->common.scope) {
		zend_class_entry *ce = called_scope ? called_scope : fn->common.scope;
		call = fh_ast_node(ctx, ZEND_AST_STATIC_CALL, 0, 3);
		call->child[0] = fh_ast_string(ctx, ce->name);
		call->child[1] = fh_ast_string(ctx, fn->common.function_name);
		call->child[2] = (zend_ast *) fcc;
	} else {
		call = fh_ast_node(ctx, ZEND_AST_CALL, 0, 2);
		call->child[0] = fh_ast_string(ctx, fn->common.function_name);
		call->child[1] = (zend_ast *) fcc;
	}
	return call;
}

static zend_ast *fh_ast_from_value(fh_copier *ctx, zval *value) {
	ZVAL_DEREF(value);
	if (Z_TYPE_P(value) == IS_OBJECT) {
		zend_object *obj = Z_OBJ_P(value);
		if (obj->ce->ce_flags & ZEND_ACC_ENUM) {
			zend_ast *node = fh_ast_node(ctx, ZEND_AST_CLASS_CONST, ZEND_FETCH_CLASS_EXCEPTION, 2);
			node->child[0] = fh_ast_string(ctx, obj->ce->name);
			node->child[1] = fh_ast_zval(ctx, zend_enum_fetch_case_name(obj));
			return node;
		}
		return obj->ce == zend_ce_closure ? fh_ast_from_closure(ctx, obj) : NULL;
	}
	if (Z_TYPE_P(value) == IS_ARRAY && fh_has_objects(Z_ARRVAL_P(value))) {
		zend_ast_list *list = fh_ast_list(ctx, ZEND_AST_ARRAY, zend_hash_num_elements(Z_ARRVAL_P(value)));
		zend_ulong h;
		zend_string *key;
		zval *z, k;
		uint32_t i = 0;
		ZEND_HASH_FOREACH_KEY_VAL(Z_ARRVAL_P(value), h, key, z) {
			zend_ast *elem = fh_ast_node(ctx, ZEND_AST_ARRAY_ELEM, 0, 2);
			if (key) {
				ZVAL_STR(&k, key);
			} else {
				ZVAL_LONG(&k, h);
			}
			elem->child[0] = fh_ast_from_value(ctx, z);
			elem->child[1] = fh_ast_zval(ctx, &k);
			if (!elem->child[0]) {
				return NULL;
			}
			list->child[i++] = elem;
		} ZEND_HASH_FOREACH_END();
		return (zend_ast *) list;
	}
	return Z_TYPE_P(value) == IS_RESOURCE ? NULL : fh_ast_zval(ctx, value);
}

/* A case that was already evaluated goes back to what the compiler generated. */
static void fh_copy_enum_case(fh_copier *ctx, zval *z) {
	zend_object *obj = Z_OBJ_P(z);
	zend_ast *node = fh_ast_node(ctx, ZEND_AST_CONST_ENUM_INIT, 0, 4);
	zval id;

	ZVAL_LONG(&id, zend_enum_fetch_case_id(obj));
	node->child[0] = fh_ast_string(ctx, obj->ce->name);
	node->child[1] = fh_ast_zval(ctx, &id);
	node->child[2] = fh_ast_zval(ctx, zend_enum_fetch_case_name(obj));
	if (obj->ce->enum_backing_type != IS_UNDEF) {
		node->child[3] = fh_ast_zval(ctx, zend_enum_fetch_case_value(obj));
	}
	fh_copy_ast(ctx, z, node);
}
/* }}} */

/* Turns a bitwise copy of a source zval into one of the target. u2 is kept. */
static void fh_copy_zval(fh_copier *ctx, zval *z) {
	zend_ast *node;

	if (Z_TYPE_P(z) == IS_REFERENCE) {
		zval *inner = Z_REFVAL_P(z);
		ZVAL_COPY_VALUE(z, inner);
	}
	switch (Z_TYPE_P(z)) {
		case IS_STRING: {
			zend_string *str = fh_copy_string(ctx, Z_STR_P(z));
			ZVAL_STR(z, str);
			break;
		}
		case IS_ARRAY: {
			HashTable *src = Z_ARR_P(z), *dst;
			if (fh_is_static(ctx, &src->gc)) {
				break;
			}
			bool multi = fh_is_multi(&src->gc);
			if (multi && (dst = fh_map_get(&ctx->map, src))) {
				if (!(GC_FLAGS(dst) & GC_IMMUTABLE)) {
					GC_ADDREF(dst);
				}
			} else if (!ctx->owned && fh_has_objects(src)) {
				goto expression;
			} else {
				dst = fh_copy_array(ctx, src);
				if (multi) {
					fh_map_put(&ctx->map, src, dst);
				}
			}
			Z_ARR_P(z) = dst;
			Z_TYPE_INFO_P(z) = (GC_FLAGS(dst) & GC_IMMUTABLE) ? IS_ARRAY : IS_ARRAY_EX;
			break;
		}
		case IS_CONSTANT_AST:
			if (!fh_is_static(ctx, &Z_AST_P(z)->gc)) {
				fh_copy_ast(ctx, z, Z_ASTVAL_P(z));
			}
			break;
		case IS_OBJECT:
expression:
			node = ctx->owned ? NULL : fh_ast_from_value(ctx, z);
			if (node) {
				fh_copy_ast(ctx, z, node);
			} else {
				ZVAL_NULL(z);
			}
			break;
		case IS_RESOURCE:
		case IS_PTR:
		case IS_INDIRECT:
			ZVAL_NULL(z);
			break;
		default:
			break;
	}
}

/* {{{ copier: functions */

/* Is immutable code in shared memory? Otherwise it belongs to an image, which does
 * not live forever. */
static zend_always_inline bool fh_has_shm(void) {
	return zend_inheritance_cache_get != NULL;
}

static zend_always_inline bool fh_class_is_static(const zend_class_entry *ce) {
	return ce->type == ZEND_INTERNAL_CLASS || ((ce->ce_flags & ZEND_ACC_IMMUTABLE) && fh_has_shm());
}

static zend_always_inline bool fh_function_is_static(const zend_function *fn) {
	return fn->type == ZEND_USER_FUNCTION
		? (fn->common.fn_flags & ZEND_ACC_IMMUTABLE) && fh_has_shm()
		: !(fn->common.fn_flags & ZEND_ACC_ARENA_ALLOCATED);
}

/*
 * Without OPcache an image takes its place: one snapshot of all linked classes and
 * named functions of a thread, made by the first start() and used in place by all
 * threads it starts, and by theirs. Like code in shared memory it is immutable;
 * what a thread adds to it (static members, evaluated constants, run-time caches)
 * is found through that thread's map_ptr table.
 *
 * It is made anew when the tables or the state of a class have changed. Everybody
 * whose tables contain it holds a reference until the very end of the request.
 */
struct _fh_image {
	fh_snapshot *snap;     /* what the next thread gets */
	fh_snapshot *base;     /* what our own tables contain, if we inherited one */
	bool inherited;        /* both are the same */
	fh_list classes;       /* the source, unless inherited */
	fh_named *functions;
	fh_map map;            /* source -> image */
};

static TSRM_TLS fh_image fh_request_image;

static void *fh_image_get(const fh_image *image, const void *from, bool immutable) {
	return !image ? NULL : image->inherited ? (immutable ? (void *) from : NULL) : fh_map_get(&image->map, from);
}

static zend_always_inline zend_class_entry *fh_map_class(const fh_copier *ctx, zend_class_entry *ce) {
	zend_class_entry *dst;
	if (!ce) {
		return NULL;
	}
	if (fh_class_is_static(ce)) {
		return UNEXPECTED(ctx->mixed) && (dst = fh_map_get(&ctx->map, ce)) ? dst : ce;
	}
	dst = fh_map_get(&ctx->map, ce);
	return dst ? dst : fh_image_get(ctx->image, ce, (ce->ce_flags & ZEND_ACC_IMMUTABLE) != 0);
}

/* Finds the copy of a function that belongs to something else. */
static zend_function *fh_map_function(const fh_copier *ctx, zend_function *fn) {
	zend_function *dst;
	if (!fn) {
		return NULL;
	}
	if (fh_function_is_static(fn)) {
		return UNEXPECTED(ctx->mixed) && (dst = fh_map_get(&ctx->map, fn)) ? dst : fn;
	}
	if ((dst = fh_map_get(&ctx->map, fn))
	 || (dst = fh_image_get(ctx->image, fn, (fn->common.fn_flags & ZEND_ACC_IMMUTABLE) != 0))) {
		return dst;
	}
	/* Copies of internal functions that OPcache made for its classes carry no
	 * mark, but everything outside of shared memory has been mapped by now. */
	return fn->type == ZEND_INTERNAL_FUNCTION ? fn : NULL;
}

static const zend_property_info *fh_map_property(const fh_copier *ctx, const zend_property_info *info) {
	const zend_property_info *dst;
	if (!info) {
		return NULL;
	}
	if ((dst = fh_map_get(&ctx->map, info))) {
		return dst;
	}
	return fh_class_is_static(info->ce) ? info : NULL;
}

static void fh_copy_body(fh_copier *ctx, zend_op_array *dst, const zend_op_array *src) {
	size_t ops = ZEND_MM_ALIGNED_SIZE_EX(sizeof(zend_op) * src->last, 16);
	size_t literals = sizeof(zval) * src->last_literal;

	if (src->fn_flags & ZEND_ACC_DONE_PASS_TWO) {
		/* One block as pass_two() lays it out; operands are relative. */
		char *block = fh_part(ctx, MAX(ops + literals, 1));
		memcpy(block, src->opcodes, sizeof(zend_op) * src->last);
		dst->opcodes = (zend_op *) block;
		dst->literals = NULL;
		if (src->last_literal) {
			dst->literals = memcpy(block + ops, src->literals, literals);
			ptrdiff_t moved = (ptrdiff_t) ops - ((char *) src->literals - (char *) src->opcodes);
			if (moved) {
				for (zend_op *op = dst->opcodes, *end = op + dst->last; op < end; op++) {
					if (op->op1_type == IS_CONST) {
						op->op1.constant += (uint32_t) moved;
					}
					if (op->op2_type == IS_CONST) {
						op->op2.constant += (uint32_t) moved;
					}
				}
			}
		}
	} else {
		dst->opcodes = fh_part_dup(ctx, src->opcodes, MAX(sizeof(zend_op) * src->last, 1));
		dst->literals = fh_part_dup(ctx, src->literals, literals);
	}
	for (uint32_t i = 0; i < dst->last_literal; i++) {
		fh_copy_zval(ctx, &dst->literals[i]);
	}

	dst->refcount = NULL; /* images: nobody counts what all threads use */
	if (!ctx->shared) {
		dst->refcount = fh_part(ctx, sizeof(uint32_t));
		*dst->refcount = ctx->owned ? 1 : FH_IMMORTAL;
	}
	dst->vars = fh_part_dup(ctx, src->vars, sizeof(zend_string *) * src->last_var);
	if (dst->vars) {
		for (int i = 0; i < dst->last_var; i++) {
			dst->vars[i] = fh_copy_string(ctx, dst->vars[i]);
		}
	}
	dst->live_range = fh_part_dup(ctx, src->live_range, sizeof(zend_live_range) * src->last_live_range);
	dst->try_catch_array = fh_part_dup(ctx, src->try_catch_array, sizeof(zend_try_catch_element) * src->last_try_catch);
	dst->filename = fh_copy_string(ctx, src->filename);
	dst->doc_comment = fh_copy_comment(ctx, src->doc_comment);
	dst->attributes = fh_copy_attributes(ctx, src->attributes);
	if (src->static_variables) {
		dst->static_variables = fh_copy_array(ctx, src->static_variables);
	}
	if (src->arg_info) {
		uint32_t first = src->fn_flags & ZEND_ACC_HAS_RETURN_TYPE ? 1 : 0;
		uint32_t count = src->num_args + first + (src->fn_flags & ZEND_ACC_VARIADIC ? 1 : 0);
		zend_arg_info *info = fh_part_dup(ctx, src->arg_info - first, sizeof(zend_arg_info) * count);
		for (uint32_t i = 0; i < count; i++) {
			info[i].name = fh_copy_string(ctx, info[i].name);
			info[i].default_value = NULL;
			info[i].doc_comment = fh_copy_comment(ctx, info[i].doc_comment);
			fh_copy_type(ctx, &info[i].type);
		}
		dst->arg_info = info + first;
	}
	if (src->num_dynamic_func_defs) {
		dst->dynamic_func_defs = fh_part(ctx, sizeof(zend_op_array *) * src->num_dynamic_func_defs);
		for (uint32_t i = 0; i < src->num_dynamic_func_defs; i++) {
			dst->dynamic_func_defs[i] = (zend_op_array *) fh_copy_function(ctx, (const zend_function *) src->dynamic_func_defs[i]);
		}
	}
	/* What extensions attached to the original (the JIT only does so for shared
	 * memory) describes the original's opcodes. */
	memset(dst->reserved, 0, sizeof(dst->reserved));
}

/* Copy of a function for a table or list that owns it. Functions that inheritance
 * or closures share in the source are shared in the target as well. */
static zend_function *fh_copy_function(fh_copier *ctx, const zend_function *src) {
	zend_function *dst;

	if (fh_function_is_static(src)
	 && !(UNEXPECTED(ctx->mixed) && src->common.scope && fh_map_get(&ctx->map, src->common.scope))) {
		return (zend_function *) src;
	}
	if ((dst = fh_map_get(&ctx->map, src))) {
		if (dst->type == ZEND_USER_FUNCTION && dst->op_array.refcount) {
			++*dst->op_array.refcount;
		}
		if (dst->common.function_name) {
			zend_string_addref(dst->common.function_name);
		}
		return dst;
	}

	if (src->type == ZEND_INTERNAL_FUNCTION) {
		dst = memcpy(fh_bump(ctx, sizeof(zend_internal_function)), src, sizeof(zend_internal_function));
		fh_map_put(&ctx->map, src, dst);
		dst->common.scope = fh_map_class(ctx, src->common.scope);
		dst->common.prototype = fh_map_function(ctx, src->common.prototype);
		if (!(GC_FLAGS(src->common.function_name) & IS_STR_PERMANENT)) {
			/* The engine releases it as a persistent string. */
			dst->common.function_name = fh_bump(ctx, _ZSTR_STRUCT_SIZE(ZSTR_LEN(src->common.function_name)));
			memcpy(dst->common.function_name, src->common.function_name, _ZSTR_STRUCT_SIZE(ZSTR_LEN(src->common.function_name)));
			GC_TYPE_INFO(dst->common.function_name) = GC_STRING | (IS_STR_INTERNED << GC_FLAGS_SHIFT);
			zend_string_hash_val(dst->common.function_name);
		}
		if (ZEND_MAP_PTR(src->common.run_time_cache) && !ZEND_MAP_PTR_IS_OFFSET(src->common.run_time_cache)) {
			/* cases(), from() and tryFrom() of an enum have their own. In a
			 * snapshot the pointer merely says that there has to be one. */
			static void *placeholder[1];
			ZEND_MAP_PTR_INIT(dst->common.run_time_cache, ctx->snap
				? placeholder
				: zend_arena_calloc(&CG(arena), 1, zend_internal_run_time_cache_reserved_size()));
		}
		return dst;
	}

	const zend_op_array *from = &src->op_array;
	dst = memcpy(fh_bump(ctx, sizeof(zend_op_array)), src, sizeof(zend_op_array));
	fh_map_put(&ctx->map, src, dst);

	zend_op_array *op_array = &dst->op_array;
	op_array->fn_flags &= ~(ZEND_ACC_HEAP_RT_CACHE | ZEND_ACC_PRELOADED);
	ZEND_MAP_PTR_INIT(op_array->run_time_cache, NULL);
	ZEND_MAP_PTR_INIT(op_array->static_variables_ptr, NULL);
	op_array->function_name = fh_copy_string(ctx, from->function_name);
	op_array->scope = fh_map_class(ctx, from->scope);
	op_array->prototype = fh_map_function(ctx, from->prototype);
	op_array->prop_info = fh_map_property(ctx, from->prop_info);
	if (ctx->shared) {
		op_array->fn_flags |= ZEND_ACC_IMMUTABLE;
		ZEND_MAP_PTR_INIT(op_array->run_time_cache, fh_image_slot(ctx));
		if (from->static_variables) {
			ZEND_MAP_PTR_INIT(op_array->static_variables_ptr, fh_image_slot(ctx));
		}
	} else {
		op_array->fn_flags &= ~ZEND_ACC_IMMUTABLE;
	}

	if (!from->refcount && fh_has_shm() && !fh_in_script_arena(ctx, from->opcodes)) {
		return dst; /* the body is in shared memory */
	}

	/* Trait methods, closures and their origin have separate headers but one body. */
	const void *body = from->refcount ? (const void *) from->refcount : (const void *) from->opcodes;
	const zend_op_array *known = fh_map_get(&ctx->map, body);
	if (known) {
		op_array->refcount = known->refcount;
		op_array->opcodes = known->opcodes;
		op_array->literals = known->literals;
		op_array->vars = known->vars;
		op_array->live_range = known->live_range;
		op_array->try_catch_array = known->try_catch_array;
		op_array->filename = known->filename;
		op_array->doc_comment = known->doc_comment;
		op_array->attributes = known->attributes;
		op_array->static_variables = known->static_variables;
		op_array->arg_info = known->arg_info;
		op_array->dynamic_func_defs = known->dynamic_func_defs;
		memcpy(op_array->reserved, known->reserved, sizeof(op_array->reserved));
		if (op_array->refcount) {
			++*op_array->refcount;
		}
	} else {
		fh_copy_body(ctx, op_array, from);
		fh_map_put(&ctx->map, body, op_array);
	}
	return dst;
}
/* }}} */

/* {{{ copier: classes */
static bool fh_list_has(const fh_list *list, const zend_class_entry *ce) {
	for (uint32_t i = 0; i < list->count; i++) {
		if (list->data[i].ce == ce) {
			return true;
		}
	}
	return false;
}

static fh_entry *fh_list_add(fh_list *list, zend_string *key, zend_class_entry *ce, bool alias) {
	if (list->count == list->size) {
		list->size = list->size ? list->size * 2 : 16;
		list->data = perealloc(list->data, sizeof(fh_entry) * list->size, 1);
	}
	fh_entry *entry = &list->data[list->count++];
	entry->key = key;
	entry->ce = ce;
	entry->flags = ce->ce_flags;
	entry->alias = alias;
	entry->own_key = false;
	return entry;
}

/* Adds a class under its own name. */
static void fh_list_add_class(fh_list *list, zend_class_entry *ce) {
	zend_string *key = zend_string_alloc(ZSTR_LEN(ce->name), 1);
	zend_str_tolower_copy(ZSTR_VAL(key), ZSTR_VAL(ce->name), ZSTR_LEN(ce->name));
	zend_string_hash_val(key);
	fh_list_add(list, key, ce, false)->own_key = true;
}

static void fh_copy_class(fh_copier *ctx, const zend_class_entry *src, zend_class_entry *dst);

/* Parent or interface; has to be complete before the class using it. */
static zend_class_entry *fh_copy_dependency(fh_copier *ctx, zend_class_entry *src) {
	zend_class_entry *dst = fh_map_class(ctx, src);
	if (!dst) {
		dst = fh_bump(ctx, sizeof(zend_class_entry));
		memset(dst, 0, sizeof(zend_class_entry));
		fh_map_put(&ctx->map, src, dst);
		fh_list_add_class(&ctx->extra, src);
	}
	if (!dst->type) {
		fh_copy_class(ctx, src, dst);
	}
	return dst;
}

static zend_property_info *fh_copy_property(fh_copier *ctx, const zend_property_info *src, zend_class_entry *ce) {
	zend_property_info *dst = memcpy(fh_bump(ctx, sizeof(*dst)), src, sizeof(*dst));
	fh_map_put(&ctx->map, src, dst);
	dst->name = fh_copy_string(ctx, src->name);
	dst->doc_comment = fh_copy_comment(ctx, src->doc_comment);
	dst->attributes = fh_copy_attributes(ctx, src->attributes);
	dst->ce = ce;
	fh_copy_type(ctx, &dst->type);
	dst->prototype = fh_map_property(ctx, src->prototype);
	if (src->prototype && !dst->prototype) {
		dst->prototype = dst;
	}
	return dst;
}

static zend_class_constant *fh_copy_constant(fh_copier *ctx, const zend_class_constant *src, zend_class_entry *ce, uint32_t flags) {
	zend_class_constant *dst = memcpy(fh_bump(ctx, sizeof(*dst)), src, sizeof(*dst));
	Z_CONSTANT_FLAGS(dst->value) |= flags;
	Z_CONSTANT_FLAGS(dst->value) &= ~CONST_RECURSIVE;
	if (Z_TYPE(src->value) == IS_OBJECT && (ZEND_CLASS_CONST_FLAGS(src) & ZEND_CLASS_CONST_IS_CASE)) {
		fh_copy_enum_case(ctx, &dst->value);
	} else {
		fh_copy_zval(ctx, &dst->value);
	}
	dst->doc_comment = fh_copy_comment(ctx, src->doc_comment);
	dst->attributes = fh_copy_attributes(ctx, src->attributes);
	dst->ce = ce;
	fh_copy_type(ctx, &dst->type);
	return dst;
}

static zend_class_constant *fh_class_constant(fh_copier *ctx, zend_class_constant *src, zend_string *key, const zend_class_entry *owner, zend_class_entry *ce) {
	zend_class_constant *dst;

	if (src->ce == owner) {
		dst = fh_copy_constant(ctx, src, ce, 0);
	} else if ((dst = fh_map_get(&ctx->map, src))) {
		return dst;
	} else if (fh_class_is_static(src->ce) && !(ctx->mixed && fh_map_get(&ctx->map, src->ce))) {
		/* Either the constant of the immutable class itself or a copy of it that
		 * was or will be evaluated by the source thread. */
		zend_class_constant *origin = zend_hash_find_ptr(&src->ce->constants_table, key);
		if (origin == src) {
			return src;
		}
		dst = fh_copy_constant(ctx, origin ? origin : src, src->ce, CONST_OWNED);
	} else {
		zend_class_entry *from = fh_map_class(ctx, src->ce);
		dst = fh_copy_constant(ctx, src, from ? from : ce, CONST_OWNED);
	}
	fh_map_put(&ctx->map, src, dst);
	return dst;
}

static zend_class_name *fh_copy_class_names(fh_copier *ctx, const zend_class_name *src, uint32_t count) {
	zend_class_name *dst = fh_bump(ctx, sizeof(zend_class_name) * count);
	for (uint32_t i = 0; i < count; i++) {
		dst[i].name = fh_copy_string(ctx, src[i].name);
		dst[i].lc_name = fh_copy_string(ctx, src[i].lc_name);
	}
	return dst;
}

static void fh_copy_trait_info(fh_copier *ctx, zend_class_entry *dst, const zend_class_entry *src) {
	uint32_t count;

	dst->trait_names = fh_copy_class_names(ctx, src->trait_names, src->num_traits);
	if (src->trait_aliases) {
		for (count = 0; src->trait_aliases[count]; count++);
		dst->trait_aliases = fh_bump(ctx, sizeof(zend_trait_alias *) * (count + 1));
		for (uint32_t i = 0; i < count; i++) {
			zend_trait_alias *alias = memcpy(fh_bump(ctx, sizeof(*alias)), src->trait_aliases[i], sizeof(*alias));
			alias->trait_method.method_name = fh_copy_string(ctx, alias->trait_method.method_name);
			alias->trait_method.class_name = fh_copy_string(ctx, alias->trait_method.class_name);
			alias->alias = fh_copy_string(ctx, alias->alias);
			dst->trait_aliases[i] = alias;
		}
		dst->trait_aliases[count] = NULL;
	}
	if (src->trait_precedences) {
		for (count = 0; src->trait_precedences[count]; count++);
		dst->trait_precedences = fh_bump(ctx, sizeof(zend_trait_precedence *) * (count + 1));
		for (uint32_t i = 0; i < count; i++) {
			const zend_trait_precedence *from = src->trait_precedences[i];
			size_t size = offsetof(zend_trait_precedence, exclude_class_names) + sizeof(zend_string *) * from->num_excludes;
			zend_trait_precedence *to = memcpy(fh_bump(ctx, size), from, size);
			to->trait_method.method_name = fh_copy_string(ctx, to->trait_method.method_name);
			to->trait_method.class_name = fh_copy_string(ctx, to->trait_method.class_name);
			for (uint32_t j = 0; j < to->num_excludes; j++) {
				to->exclude_class_names[j] = fh_copy_string(ctx, to->exclude_class_names[j]);
			}
			dst->trait_precedences[i] = to;
		}
		dst->trait_precedences[count] = NULL;
	}
}

static void fh_copy_class(fh_copier *ctx, const zend_class_entry *src, zend_class_entry *dst) {
	uint32_t ast = 0;
	Bucket *p, *end;

	memcpy(dst, src, sizeof(zend_class_entry));
	dst->refcount = 0; /* counted by fh_insert_class() */
	dst->ce_flags &= ~(ZEND_ACC_FILE_CACHED | ZEND_ACC_PRELOADED | ZEND_ACC_CACHEABLE | ZEND_ACC_IMMUTABLE);
	dst->ce_flags |= ZEND_ACC_CACHED;
	dst->inheritance_cache = NULL;
	dst->backed_enum_table = NULL;
	ZEND_MAP_PTR_INIT(dst->static_members_table, NULL);
	ZEND_MAP_PTR_INIT(dst->mutable_data, NULL);

	dst->name = fh_copy_class_name(ctx, src->name);
	dst->info.user.filename = fh_copy_string(ctx, src->info.user.filename);
	dst->doc_comment = fh_copy_comment(ctx, src->doc_comment);
	dst->attributes = fh_copy_attributes(ctx, src->attributes);

	if (src->ce_flags & ZEND_ACC_RESOLVED_PARENT) {
		dst->parent = fh_copy_dependency(ctx, src->parent);
	} else if (src->parent_name) {
		dst->parent_name = fh_copy_string(ctx, src->parent_name);
	}
	if (src->num_interfaces) {
		if (src->ce_flags & ZEND_ACC_RESOLVED_INTERFACES) {
			dst->interfaces = fh_class_part(ctx, sizeof(zend_class_entry *) * src->num_interfaces);
			for (uint32_t i = 0; i < src->num_interfaces; i++) {
				dst->interfaces[i] = fh_copy_dependency(ctx, src->interfaces[i]);
			}
		} else {
			dst->interface_names = fh_copy_class_names(ctx, src->interface_names, src->num_interfaces);
		}
	}
	if (src->num_traits) {
		fh_copy_trait_info(ctx, dst, src);
	}

	/* Properties first: hooks refer to them. */
	fh_copy_table(ctx, &dst->properties_info, &src->properties_info, src->properties_info.pDestructor, fh_alloc_class_part);
	for (p = dst->properties_info.arData, end = p + dst->properties_info.nNumUsed; p < end; p++) {
		if (Z_TYPE(p->val) == IS_UNDEF) {
			continue;
		}
		const zend_property_info *info = Z_PTR(p->val), *known;
		if (info->ce != src && (known = fh_map_property(ctx, info))) {
			Z_PTR(p->val) = (void *) known;
		} else {
			Z_PTR(p->val) = fh_copy_property(ctx, info, dst);
		}
	}
	if (src->num_hooked_props) {
		for (p = dst->properties_info.arData; p < end; p++) {
			zend_property_info *info;
			if (Z_TYPE(p->val) == IS_UNDEF || (info = Z_PTR(p->val))->ce != dst || !info->hooks) {
				continue;
			}
			zend_function **hooks = fh_bump(ctx, ZEND_PROPERTY_HOOK_STRUCT_SIZE);
			for (uint32_t i = 0; i < ZEND_PROPERTY_HOOK_COUNT; i++) {
				hooks[i] = info->hooks[i] ? fh_copy_function(ctx, info->hooks[i]) : NULL;
			}
			info->hooks = hooks;
		}
	}

	fh_copy_table(ctx, &dst->function_table, &src->function_table, ZEND_FUNCTION_DTOR, fh_alloc_class_part);
	for (p = dst->function_table.arData, end = p + dst->function_table.nNumUsed; p < end; p++) {
		if (Z_TYPE(p->val) != IS_UNDEF) {
			Z_PTR(p->val) = fh_copy_function(ctx, Z_PTR(p->val));
		}
	}
#define FH_MAGIC(name) dst->name = fh_map_function(ctx, src->name)
	FH_MAGIC(constructor);
	FH_MAGIC(destructor);
	FH_MAGIC(clone);
	FH_MAGIC(__get);
	FH_MAGIC(__set);
	FH_MAGIC(__unset);
	FH_MAGIC(__isset);
	FH_MAGIC(__call);
	FH_MAGIC(__callstatic);
	FH_MAGIC(__tostring);
	FH_MAGIC(__debugInfo);
	FH_MAGIC(__serialize);
	FH_MAGIC(__unserialize);
#undef FH_MAGIC
	if (src->iterator_funcs_ptr) {
		zend_class_iterator_funcs *funcs = fh_bump(ctx, sizeof(*funcs));
#define FH_FUNC(name) funcs->name = fh_map_function(ctx, src->iterator_funcs_ptr->name)
		FH_FUNC(zf_new_iterator);
		FH_FUNC(zf_valid);
		FH_FUNC(zf_current);
		FH_FUNC(zf_key);
		FH_FUNC(zf_next);
		FH_FUNC(zf_rewind);
#undef FH_FUNC
		dst->iterator_funcs_ptr = funcs;
	}
	if (src->arrayaccess_funcs_ptr) {
		zend_class_arrayaccess_funcs *funcs = fh_bump(ctx, sizeof(*funcs));
#define FH_FUNC(name) funcs->name = fh_map_function(ctx, src->arrayaccess_funcs_ptr->name)
		FH_FUNC(zf_offsetget);
		FH_FUNC(zf_offsetexists);
		FH_FUNC(zf_offsetset);
		FH_FUNC(zf_offsetunset);
#undef FH_FUNC
		dst->arrayaccess_funcs_ptr = funcs;
	}

	fh_copy_table(ctx, &dst->constants_table, &src->constants_table, NULL, fh_alloc_class_part);
	for (p = dst->constants_table.arData, end = p + dst->constants_table.nNumUsed; p < end; p++) {
		if (Z_TYPE(p->val) != IS_UNDEF) {
			zend_class_constant *c = fh_class_constant(ctx, Z_PTR(p->val), p->key, src, dst);
			Z_PTR(p->val) = c;
			/* The engine marks deprecated constants while it reports them. */
			if (Z_TYPE(c->value) == IS_CONSTANT_AST
			 || (c->ce == dst && (ZEND_CLASS_CONST_FLAGS(c) & ZEND_ACC_DEPRECATED))) {
				ast |= ZEND_ACC_HAS_AST_CONSTANTS;
			}
		}
	}

	if (src->default_properties_count) {
		size_t size = sizeof(zval) * src->default_properties_count;
		dst->default_properties_table = memcpy(fh_class_part(ctx, size), src->default_properties_table, size);
		for (int i = 0; i < src->default_properties_count; i++) {
			fh_copy_zval(ctx, &dst->default_properties_table[i]);
			if (Z_TYPE(dst->default_properties_table[i]) == IS_CONSTANT_AST) {
				ast |= ZEND_ACC_HAS_AST_PROPERTIES;
			}
		}
		if (src->properties_info_table) {
			dst->properties_info_table = fh_bump(ctx, sizeof(zend_property_info *) * src->default_properties_count);
			for (int i = 0; i < src->default_properties_count; i++) {
				dst->properties_info_table[i] = (zend_property_info *) fh_map_property(ctx, src->properties_info_table[i]);
			}
		}
	}
	if (src->default_static_members_count) {
		size_t size = sizeof(zval) * src->default_static_members_count;
		dst->default_static_members_table = memcpy(fh_class_part(ctx, size), src->default_static_members_table, size);
		for (uint32_t i = 0; i < src->default_static_members_count; i++) {
			zval *z = &dst->default_static_members_table[i];
			if (Z_TYPE_P(z) == IS_INDIRECT) {
				/* inherited: same slot of the parent */
				zval *up = &dst->parent->default_static_members_table[i];
				ZVAL_DEINDIRECT(up);
				ZVAL_INDIRECT(z, up);
				z = up;
			} else {
				fh_copy_zval(ctx, z);
			}
			if (Z_TYPE_P(z) == IS_CONSTANT_AST) {
				ast |= ZEND_ACC_HAS_AST_STATICS;
			}
		}
	}

	/* The defaults of static members are never evaluated in place, and objects
	 * went back to expressions, so the source's idea of what is left is of no use. */
	dst->ce_flags &= ~(ZEND_ACC_HAS_AST_CONSTANTS | ZEND_ACC_HAS_AST_PROPERTIES | ZEND_ACC_HAS_AST_STATICS);
	if (ast) {
		dst->ce_flags &= ~ZEND_ACC_CONSTANTS_UPDATED;
		dst->ce_flags |= ast;
	}

	if (ctx->shared) {
		dst->ce_flags |= ZEND_ACC_IMMUTABLE;
		if (!(dst->ce_flags & ZEND_ACC_CONSTANTS_UPDATED)) {
			ZEND_MAP_PTR_INIT(dst->mutable_data, fh_image_slot(ctx));
		}
		if (dst->default_static_members_count) {
			ZEND_MAP_PTR_INIT(dst->static_members_table, fh_image_slot(ctx));
		}
	}
}

/* Could to have been declared by the same code as from? */
static bool fh_class_matches(const zend_class_entry *from, const zend_class_entry *to) {
	const uint32_t kind = ZEND_ACC_INTERFACE | ZEND_ACC_TRAIT | ZEND_ACC_ENUM | ZEND_ACC_LINKED;
	return to->type == ZEND_USER_CLASS
		&& (from->ce_flags & kind) == (to->ce_flags & kind)
		&& from->default_properties_count == to->default_properties_count
		&& from->default_static_members_count == to->default_static_members_count
		&& zend_hash_num_elements(&from->properties_info) == zend_hash_num_elements(&to->properties_info)
		&& zend_hash_num_elements(&from->function_table) == zend_hash_num_elements(&to->function_table);
}

/* Lets classes that are copied use a class the target thread already has. */
static void fh_adopt_class(fh_copier *ctx, zend_class_entry *from, zend_class_entry *to) {
	zend_string *key;
	zend_function *fn;
	zend_property_info *info, *other;
	void *c, *found;

	fh_map_put(&ctx->map, from, to);
	ZEND_HASH_MAP_FOREACH_STR_KEY_PTR(&from->properties_info, key, info) {
		if (info->ce != from || !(other = zend_hash_find_ptr(&to->properties_info, key))) {
			continue;
		}
		fh_map_put(&ctx->map, info, other);
		for (uint32_t i = 0; info->hooks && other->hooks && i < ZEND_PROPERTY_HOOK_COUNT; i++) {
			if (info->hooks[i] && other->hooks[i]) {
				fh_map_put(&ctx->map, info->hooks[i], other->hooks[i]);
			}
		}
	} ZEND_HASH_FOREACH_END();
	ZEND_HASH_MAP_FOREACH_STR_KEY_PTR(&from->function_table, key, fn) {
		if ((ctx->mixed || !fh_function_is_static(fn)) && (found = zend_hash_find_ptr(&to->function_table, key))) {
			fh_map_put(&ctx->map, fn, found);
		}
	} ZEND_HASH_FOREACH_END();
	ZEND_HASH_MAP_FOREACH_STR_KEY_PTR(&from->constants_table, key, c) {
		if ((found = zend_hash_find_ptr(&to->constants_table, key))) {
			fh_map_put(&ctx->map, c, found);
		}
	} ZEND_HASH_FOREACH_END();
}

static void fh_insert_class(fh_copier *ctx, const fh_entry *entry) {
	zend_class_entry *ce = fh_map_class(ctx, entry->ce);
	zval z, *slot;

	if (!ce) {
		return; /* alias of something that was not transferred */
	}
	if (entry->alias) {
		ZVAL_ALIAS_PTR(&z, ce);
	} else {
		ZVAL_PTR(&z, ce);
	}

	zend_string *key = fh_copy_string(ctx, entry->key);
	slot = zend_hash_add(EG(class_table), key, &z);
	if (!slot && !entry->alias) {
		slot = zend_hash_find(EG(class_table), key);
		if (Z_CE_P(slot) == ce) {
			return;
		}
		if (!(Z_CE_P(slot)->ce_flags & ZEND_ACC_LINKED) && (ce->ce_flags & ZEND_ACC_LINKED)) {
			/* So far this thread only had the bare declaration. */
			destroy_zend_class(slot);
			ZVAL_COPY_VALUE(slot, &z);
		} else if (!fh_class_is_static(ce)) {
			/* Hidden, but classes that were copied with it depend on it. */
			static atomic_uint counter;
			key = zend_strpprintf(0, "%c%s%u", '\0', &FH_KEY_PREFIX[1], atomic_fetch_add(&counter, 1));
			zend_hash_add(EG(class_table), key, &z);
			zend_string_release(key);
		} else {
			return;
		}
	}
	if (!entry->alias && !fh_class_is_static(ce)) {
		ce->refcount++;
	}
}

/*
 * A class in shared memory is linked to its parent and interfaces for good. But the
 * calling thread may know one of these under the same name from another file, say
 * because an application brings its own copy of a library. Objects of the class
 * would not be instances of what the thread's code means by that name. So here
 * classes that depend on such a one count as if they were not in shared memory: the
 * thread gets copies linked to what it has. Only the code itself stays shared.
 */
static bool fh_relink_shared(fh_copier *ctx, const fh_entry *classes, uint32_t count) {
	uint32_t i, j;

	for (i = 0; i < count; i++) {
		zend_class_entry *ce = classes[i].ce, *known;
		if (!classes[i].alias && ce->type == ZEND_USER_CLASS && fh_class_is_static(ce)
		 && (known = zend_hash_find_ptr(EG(class_table), classes[i].key)) && known != ce) {
			if (fh_class_matches(ce, known)) {
				ctx->mixed = true;
				fh_adopt_class(ctx, ce, known);
			} else if (ctx->strict && (known->ce_flags & ZEND_ACC_LINKED)) {
				return false;
			}
		}
	}
	for (i = 0; ctx->mixed && i < count; i++) {
		zend_class_entry *ce = classes[i].ce;
		if (classes[i].alias || ce->type != ZEND_USER_CLASS || !fh_class_is_static(ce)
		 || !(ce->ce_flags & ZEND_ACC_LINKED) || fh_map_get(&ctx->map, ce)
		 || zend_hash_exists(EG(class_table), classes[i].key)) {
			continue;
		}
		bool moved = false;
		for (const zend_class_entry *up = ce->parent; up && !moved; up = up->parent) {
			moved = fh_map_get(&ctx->map, up) != NULL;
		}
		for (j = 0; j < ce->num_interfaces && !moved; j++) {
			moved = fh_map_get(&ctx->map, ce->interfaces[j]) != NULL;
		}
		if (moved) {
			zend_class_entry *shell = fh_bump(ctx, sizeof(zend_class_entry));
			memset(shell, 0, sizeof(zend_class_entry));
			fh_map_put(&ctx->map, ce, shell);
		}
	}
	return true;
}

/*
 * Copies a set of classes. Shells first, so that classes can refer to each other
 * in any order, then their contents, and only then they become visible: if memory
 * runs out in between, request shutdown does not find half a class.
 */
static bool fh_copy_classes(fh_copier *ctx, const fh_entry *classes, uint32_t count) {
	uint32_t i;

	if (ctx->known && fh_has_shm() && !fh_relink_shared(ctx, classes, count)) {
		return false;
	}
	for (i = 0; i < count; i++) {
		zend_class_entry *ce = classes[i].ce, *known;
		if (classes[i].alias || fh_class_is_static(ce) || fh_map_get(&ctx->map, ce)) {
			continue;
		}
		if (!ctx->snap && (known = zend_hash_find_ptr(EG(class_table), classes[i].key))) {
			if (fh_class_matches(ce, known)) {
				fh_adopt_class(ctx, ce, known);
				continue;
			}
			if (ctx->strict && (known->ce_flags & ZEND_ACC_LINKED)) {
				return false;
			}
		}
		zend_class_entry *shell = fh_bump(ctx, sizeof(zend_class_entry));
		memset(shell, 0, sizeof(zend_class_entry));
		fh_map_put(&ctx->map, ce, shell);
	}
	for (i = 0; i < count; i++) {
		zend_class_entry *ce = classes[i].ce;
		if (!classes[i].alias && (ctx->mixed || !fh_class_is_static(ce))) {
			zend_class_entry *shell = fh_map_get(&ctx->map, ce);
			if (shell && !shell->type) {
				fh_copy_class(ctx, ce, shell);
			}
		}
	}
	if (!ctx->snap) {
		zend_hash_extend(EG(class_table), EG(class_table)->nNumUsed + count + ctx->extra.count, 0);
		for (i = 0; i < count; i++) {
			fh_insert_class(ctx, &classes[i]);
		}
		for (i = 0; i < ctx->extra.count; i++) {
			fh_insert_class(ctx, &ctx->extra.data[i]);
		}
	}
	return true;
}
/* }}} */

/* {{{ dependencies
 * What a class or function needs to find in the class table: parents and
 * interfaces, and the declarations its opcodes refer to by runtime key. */
static void fh_gather_op_array(fh_list *list, const zend_op_array *op_array);

static void fh_gather_key(fh_list *list, zend_string *key) {
	zval *z = zend_hash_find(EG(class_table), key);
	if (z && Z_CE_P(z)->type == ZEND_USER_CLASS && !fh_list_has(list, Z_CE_P(z))) {
		fh_list_add(list, ((Bucket *) z)->key, Z_CE_P(z), false);
	}
}

static void fh_gather_ast(fh_list *list, const zend_ast *ast) {
	zend_ast *node = (zend_ast *) ast;
	if (!ast || ast->kind == ZEND_AST_ZVAL || ast->kind == ZEND_AST_CONSTANT) {
		return;
	}
	if (ast->kind == ZEND_AST_OP_ARRAY) {
		fh_gather_op_array(list, ((const zend_ast_op_array *) ast)->op_array);
	} else if (ast->kind == ZEND_AST_CALLABLE_CONVERT) {
		fh_gather_ast(list, ((const zend_ast_fcc *) ast)->args);
	} else if (zend_ast_is_list(node)) {
		const zend_ast_list *children = (const zend_ast_list *) ast;
		for (uint32_t i = 0; i < children->children; i++) {
			fh_gather_ast(list, children->child[i]);
		}
	} else {
		for (uint32_t i = 0; i < zend_ast_get_num_children(node); i++) {
			fh_gather_ast(list, ast->child[i]);
		}
	}
}

static void fh_gather_zval(fh_list *list, const zval *z) {
	if (Z_TYPE_P(z) == IS_CONSTANT_AST) {
		fh_gather_ast(list, Z_ASTVAL_P(z));
	} else if (Z_TYPE_P(z) == IS_OBJECT && Z_OBJCE_P(z) == zend_ce_closure) {
		const zend_function *fn = zend_get_closure_method_def(Z_OBJ_P(z));
		if (fn->type == ZEND_USER_FUNCTION && !(fn->common.fn_flags & ZEND_ACC_FAKE_CLOSURE)) {
			fh_gather_op_array(list, &fn->op_array);
		}
	}
}

static void fh_gather_attributes(fh_list *list, HashTable *attributes) {
	zend_attribute *attr;
	if (attributes) {
		ZEND_HASH_FOREACH_PTR(attributes, attr) {
			for (uint32_t i = 0; i < attr->argc; i++) {
				fh_gather_zval(list, &attr->args[i].value);
			}
		} ZEND_HASH_FOREACH_END();
	}
}

static void fh_gather_op_array(fh_list *list, const zend_op_array *op_array) {
	if (op_array->type != ZEND_USER_FUNCTION) {
		return;
	}
	for (const zend_op *op = op_array->opcodes, *end = op + op_array->last; op < end; op++) {
		if (op->opcode == ZEND_DECLARE_ANON_CLASS) {
			fh_gather_key(list, Z_STR_P(RT_CONSTANT(op, op->op1)));
		} else if (op->opcode == ZEND_DECLARE_CLASS || op->opcode == ZEND_DECLARE_CLASS_DELAYED) {
			/* Not declared yet, or already known by its name. */
			zval *name = RT_CONSTANT(op, op->op1);
			fh_gather_key(list, Z_STR_P(name + 1));
			fh_gather_key(list, Z_STR_P(name));
		}
	}
	for (uint32_t i = 0; i < op_array->last_literal; i++) {
		fh_gather_zval(list, &op_array->literals[i]);
	}
	fh_gather_attributes(list, op_array->attributes);
	for (uint32_t i = 0; i < op_array->num_dynamic_func_defs; i++) {
		fh_gather_op_array(list, op_array->dynamic_func_defs[i]);
	}
}

static void fh_gather_class(fh_list *list, zend_class_entry *ce) {
	if (!ce || ce->type != ZEND_USER_CLASS || fh_list_has(list, ce)) {
		return;
	}
	fh_list_add_class(list, ce);
}

static void fh_gather_name(fh_list *list, zend_string *name) {
	zend_class_entry *ce = zend_hash_find_ptr_lc(EG(class_table), name);
	if (ce && (ce->ce_flags & ZEND_ACC_LINKED)) {
		fh_gather_class(list, ce);
	}
}

/* Completes the list starting with entry number from. */
static void fh_gather(fh_list *list, uint32_t from) {
	for (uint32_t n = from; n < list->count; n++) {
		zend_class_entry *ce = list->data[n].ce;
		zend_function *fn;
		zend_property_info *info;
		zend_class_constant *c;

		if (!(ce->ce_flags & ZEND_ACC_LINKED)) {
			/* A declaration still to be executed finds these by name. */
			if (ce->parent_name && !(ce->ce_flags & ZEND_ACC_RESOLVED_PARENT)) {
				fh_gather_name(list, ce->parent_name);
			}
			for (uint32_t i = 0; i < ce->num_interfaces && !(ce->ce_flags & ZEND_ACC_RESOLVED_INTERFACES); i++) {
				fh_gather_name(list, ce->interface_names[i].name);
			}
			for (uint32_t i = 0; i < ce->num_traits; i++) {
				fh_gather_name(list, ce->trait_names[i].name);
			}
		}
		if (ce->ce_flags & ZEND_ACC_RESOLVED_PARENT) {
			fh_gather_class(list, ce->parent);
		}
		if (ce->ce_flags & ZEND_ACC_RESOLVED_INTERFACES) {
			for (uint32_t i = 0; i < ce->num_interfaces; i++) {
				fh_gather_class(list, ce->interfaces[i]);
			}
		}
		fh_gather_attributes(list, ce->attributes);
		ZEND_HASH_MAP_FOREACH_PTR(&ce->function_table, fn) {
			if (fn->common.scope == ce) {
				fh_gather_op_array(list, &fn->op_array);
			}
		} ZEND_HASH_FOREACH_END();
		ZEND_HASH_MAP_FOREACH_PTR(&ce->properties_info, info) {
			if (info->ce == ce) {
				fh_gather_attributes(list, info->attributes);
				for (uint32_t i = 0; info->hooks && i < ZEND_PROPERTY_HOOK_COUNT; i++) {
					if (info->hooks[i]) {
						fh_gather_op_array(list, &info->hooks[i]->op_array);
					}
				}
			}
		} ZEND_HASH_FOREACH_END();
		ZEND_HASH_MAP_FOREACH_PTR(&ce->constants_table, c) {
			if (c->ce == ce) {
				fh_gather_attributes(list, c->attributes);
				fh_gather_zval(list, &c->value);
			}
		} ZEND_HASH_FOREACH_END();
		for (int i = 0; i < ce->default_properties_count; i++) {
			fh_gather_zval(list, &ce->default_properties_table[i]);
		}
		for (uint32_t i = 0; i < ce->default_static_members_count; i++) {
			fh_gather_zval(list, &ce->default_static_members_table[i]);
		}
	}
}
/* }}} */

/* {{{ values: constants, globals and the state of classes and functions */
typedef enum { FH_V_CONSTANT, FH_V_STATIC_PROP, FH_V_STATIC_VAR, FH_V_GLOBAL } fh_value_kind;
typedef enum { FH_V_PENDING, FH_V_DIRECT, FH_V_SHARED, FH_V_LOST } fh_value_state;

typedef struct _fh_value {
	fh_value_kind kind;
	fh_value_state state;
	const void *owner;     /* zend_constant, zend_class_entry or zend_op_array */
	zend_string *key;      /* constants and globals */
	uint32_t index;        /* slot or bucket */
	zval *slot;            /* in the creator; for DIRECT the value to copy */
	zval shared;           /* in a snapshot: number in fh_statics */
	uint32_t entry;        /* snapshots: class it belongs to */
} fh_value;

typedef struct { fh_value *data; uint32_t count, size; } fh_values;

/* Can the new thread copy the value straight from the creator's heap? */
static bool fh_is_plain(const zval *z) {
	if (Z_TYPE_P(z) != IS_ARRAY) {
		return Z_TYPE_P(z) <= IS_STRING;
	}
	if (GC_FLAGS(Z_ARR_P(z)) & GC_IMMUTABLE) {
		return true;
	}
	zval *member;
	ZEND_HASH_FOREACH_VAL(Z_ARRVAL_P(z), member) {
		if (!fh_is_plain(member)) {
			return false;
		}
	} ZEND_HASH_FOREACH_END();
	return true;
}

static fh_value *fh_values_add(fh_values *list, fh_value_kind kind, const void *owner, zval *slot) {
	if (list->count == list->size) {
		list->size = list->size ? list->size * 2 : 64;
		list->data = perealloc(list->data, sizeof(fh_value) * list->size, 1);
	}
	fh_value *value = &list->data[list->count++];
	memset(value, 0, sizeof(*value));
	value->kind = kind;
	value->owner = owner;
	value->slot = slot;
	return value;
}

static void fh_values_add_static_vars(fh_values *list, const zend_function *fn) {
	if (fn->type != ZEND_USER_FUNCTION || !fn->op_array.static_variables || !ZEND_MAP_PTR(fn->op_array.static_variables_ptr)) {
		return;
	}
	HashTable *vars = ZEND_MAP_PTR_GET(fn->op_array.static_variables_ptr);
	if (!vars) {
		return;
	}
	for (uint32_t i = 0; i < vars->nNumUsed; i++) {
		/* The engine makes it a reference once it is initialized. */
		if (Z_TYPE(vars->arData[i].val) == IS_REFERENCE) {
			fh_values_add(list, FH_V_STATIC_VAR, fn, &vars->arData[i].val)->index = i;
		}
	}
}

static void fh_values_add_class(fh_values *list, zend_class_entry *ce) {
	zval *members;

	if (ce->type != ZEND_USER_CLASS) {
		return;
	}
	if (ce->default_static_members_count && ZEND_MAP_PTR(ce->static_members_table) && (members = CE_STATIC_MEMBERS(ce))) {
		for (uint32_t i = 0; i < ce->default_static_members_count; i++) {
			if (Z_TYPE(members[i]) != IS_INDIRECT && Z_TYPE(members[i]) != IS_CONSTANT_AST) {
				fh_values_add(list, FH_V_STATIC_PROP, ce, &members[i])->index = i;
			}
		}
	}
	if (ce->ce_flags & ZEND_HAS_STATIC_IN_METHODS) {
		zend_function *fn;
		zend_property_info *info;
		ZEND_HASH_MAP_FOREACH_PTR(&ce->function_table, fn) {
			if (fn->common.scope == ce) {
				fh_values_add_static_vars(list, fn);
			}
		} ZEND_HASH_FOREACH_END();
		if (ce->num_hooked_props) {
			ZEND_HASH_MAP_FOREACH_PTR(&ce->properties_info, info) {
				for (uint32_t i = 0; info->ce == ce && info->hooks && i < ZEND_PROPERTY_HOOK_COUNT; i++) {
					if (info->hooks[i] && info->hooks[i]->common.scope == ce) {
						fh_values_add_static_vars(list, info->hooks[i]);
					}
				}
			} ZEND_HASH_FOREACH_END();
		}
	}
}

/* Creates the local value; false if there is nothing but null to offer. */
static bool fh_inherit_value(fh_copier *ctx, zval *dst, const fh_value *value) {
	if (value->state == FH_V_DIRECT) {
		ZVAL_COPY_VALUE(dst, value->slot);
		fh_copy_zval(ctx, dst);
		return true;
	}
	if (value->state == FH_V_SHARED) {
		bool loaded = fh_value_load(dst, &value->shared);
		if (EG(exception)) {
			zend_clear_exception();
		}
		if (loaded) {
			return true;
		}
	}
	ZVAL_NULL(dst);
	return false;
}

/* Loading a value may run user code and throw. An exception without any frame
 * would be fatal, and one that is already pending must survive. */
typedef struct { zend_execute_data frame; zend_object *exception; } fh_sandbox;

static void fh_sandbox_enter(fh_sandbox *box) {
	static zend_internal_function caller = { .type = ZEND_INTERNAL_FUNCTION };
	memset(box, 0, sizeof(*box));
	box->frame.func = (zend_function *) &caller;
	box->frame.prev_execute_data = EG(current_execute_data);
	box->exception = EG(exception);
	EG(current_execute_data) = &box->frame;
	EG(exception) = NULL;
}

static void fh_sandbox_leave(fh_sandbox *box) {
	EG(current_execute_data) = box->frame.prev_execute_data;
	EG(exception) = box->exception;
}

static void fh_inherit_values(fh_copier *ctx, const fh_value *values, uint32_t count) {
	for (uint32_t i = 0; i < count; i++) {
		const fh_value *value = &values[i];
		zval z;

		switch (value->kind) {
			case FH_V_CONSTANT: {
				const zend_constant *from = value->owner;
				if (zend_hash_exists(EG(zend_constants), value->key)) {
					break;
				}
				fh_inherit_value(ctx, &z, value);
				ctx->owned = false;
				zend_constant *c = emalloc(sizeof(*c));
				ZVAL_COPY_VALUE(&c->value, &z);
				ZEND_CONSTANT_SET_FLAGS(c, ZEND_CONSTANT_FLAGS(from) & ~CONST_PERSISTENT, PHP_USER_CONSTANT);
				c->name = fh_copy_string(ctx, from->name);
				c->filename = fh_copy_string(ctx, from->filename);
				c->attributes = fh_copy_attributes(ctx, from->attributes);
				zend_hash_add_ptr(EG(zend_constants), fh_copy_string(ctx, value->key), c);
				ctx->owned = true;
				break;
			}
			case FH_V_STATIC_PROP: {
				zend_class_entry *ce = fh_map_class(ctx, (zend_class_entry *) value->owner);
				if (!ce || value->index >= ce->default_static_members_count) {
					break;
				}
				if (!CE_STATIC_MEMBERS(ce)) {
					zend_class_init_statics(ce);
				}
				if (!fh_inherit_value(ctx, &z, value)) {
					zend_property_info *info;
					ZEND_HASH_MAP_FOREACH_PTR(&ce->properties_info, info) {
						if ((info->flags & ZEND_ACC_STATIC) && info->offset == value->index
						 && ZEND_TYPE_IS_SET(info->type) && !ZEND_TYPE_ALLOW_NULL(info->type)) {
							ZVAL_UNDEF(&z); /* uninitialized */
						}
					} ZEND_HASH_FOREACH_END();
				}
				zval *slot = CE_STATIC_MEMBERS(ce) + value->index;
				ZVAL_DEINDIRECT(slot);
				zval_ptr_dtor(slot);
				ZVAL_COPY_VALUE(slot, &z);
				break;
			}
			case FH_V_STATIC_VAR: {
				zend_function *fn = fh_map_function(ctx, (zend_function *) value->owner);
				if (!fn || !fn->op_array.static_variables) {
					break;
				}
				fh_inherit_value(ctx, &z, value);
				HashTable *vars = ZEND_MAP_PTR_GET(fn->op_array.static_variables_ptr);
				if (!vars) {
					vars = zend_array_dup(fn->op_array.static_variables);
					ZEND_MAP_PTR_SET(fn->op_array.static_variables_ptr, vars);
				}
				if (value->index >= vars->nNumUsed) {
					zval_ptr_dtor(&z);
					break;
				}
				zval *slot = &vars->arData[value->index].val;
				zval_ptr_dtor(slot);
				ZVAL_NEW_REF(slot, &z);
				break;
			}
			case FH_V_GLOBAL: {
				fh_inherit_value(ctx, &z, value);
				zend_string *key = fh_copy_string(ctx, value->key);
				zend_hash_update(&EG(symbol_table), key, &z);
				zend_string_release(key);
				/* Do not let the compiler replace $_SERVER and the like. */
				zend_auto_global *global = zend_hash_find_ptr(CG(auto_globals), value->key);
				if (global) {
					global->armed = false;
				}
				break;
			}
		}
	}
}

/* }}} */

/* {{{ statics of classes in a snapshot
 *
 * A snapshot carries the values that static members and static variables had when
 * it was made. Plain ones are part of the snapshot. Others are shared values that
 * may refer to the very class they belong to (think of singletons), a cycle that
 * nobody could free. Therefore they only live until the request that made the
 * snapshot ends; whoever comes later finds null, as for any value that cannot be
 * transferred.
 */
typedef struct _fh_statics {
	struct _fh_statics *next;   /* of the same request */
	uint32_t refs;              /* guarded by fh_statics_lock */
	fh_snapshot *snap;          /* one reference */
	uint32_t count;
	zval values[1];             /* undefined if the value could not be saved */
} fh_statics;

static pthread_mutex_t fh_statics_lock = PTHREAD_MUTEX_INITIALIZER;

/* Snapshots this thread is working on. Values may refer to the same classes. */
typedef struct _fh_pending {
	struct _fh_pending *up;
	fh_snapshot *snap;
	const zend_class_entry *ce;
} fh_pending;

static TSRM_TLS fh_pending *fh_saving, *fh_declaring;

/* Releases the values while the request can still run destructors. It is an object
 * because the engine tells objects before it tells extensions. */
typedef struct {
	fh_statics *statics;
	zend_object_handlers handlers;
	zend_object std;
} fh_keeper;

static TSRM_TLS fh_keeper *fh_request_keeper;

void fh_copy_fork(fh_fork_phase phase) {
	if (phase == FH_FORK_PREPARE) {
		pthread_mutex_lock(&fh_statics_lock);
	} else {
		pthread_mutex_unlock(&fh_statics_lock);
	}
}

static void fh_statics_release(fh_statics *statics) {
	pthread_mutex_lock(&fh_statics_lock);
	bool last = --statics->refs == 0;
	pthread_mutex_unlock(&fh_statics_lock);
	if (last) {
		for (uint32_t i = 0; i < statics->count; i++) {
			fh_value_free(&statics->values[i]);
		}
		free(statics);
	}
}

static fh_statics *fh_statics_get(fh_snapshot *snap) {
	pthread_mutex_lock(&fh_statics_lock);
	fh_statics *statics = snap->statics;
	if (statics) {
		statics->refs++;
	}
	pthread_mutex_unlock(&fh_statics_lock);
	return statics;
}

static void fh_keeper_release(zend_object *obj) {
	fh_keeper *keeper = (fh_keeper *) ((char *) obj - offsetof(fh_keeper, std));
	fh_statics *statics;
	while ((statics = keeper->statics)) {
		fh_snapshot *snap = statics->snap;
		keeper->statics = statics->next;
		pthread_mutex_lock(&fh_statics_lock);
		snap->statics = NULL;
		pthread_mutex_unlock(&fh_statics_lock);
		fh_statics_release(statics);
		fh_snapshot_free(snap);
	}
}

static void fh_keeper_free(zend_object *obj) {
	fh_keeper_release(obj);
	zend_object_std_dtor(obj);
	/* The memory is left to fh_copy_deactivate(): nobody drops a reference. */
}

static void fh_statics_publish(fh_statics *statics) {
	fh_keeper *keeper = fh_request_keeper;
	if (!keeper) {
		keeper = ecalloc(1, sizeof(*keeper));
		zend_object_std_init(&keeper->std, zend_standard_class_def);
		keeper->handlers = std_object_handlers;
		keeper->handlers.offset = offsetof(fh_keeper, std);
		keeper->handlers.dtor_obj = fh_keeper_release;
		keeper->handlers.free_obj = fh_keeper_free;
		keeper->std.handlers = &keeper->handlers;
		fh_request_keeper = keeper;
	}
	statics->next = keeper->statics;
	keeper->statics = statics;
	pthread_mutex_lock(&fh_statics_lock);
	statics->snap->statics = statics;
	pthread_mutex_unlock(&fh_statics_lock);
}

/* First step, part of making the snapshot: notes all values, copies plain ones. */
static void fh_snapshot_plain_values(fh_copier *ctx, const fh_list *list, fh_values *values) {
	fh_snapshot *snap = ctx->snap;
	uint32_t i, n = 0;

	for (i = 0; i < list->count; i++) {
		n = values->count;
		fh_values_add_class(values, list->data[i].ce);
		for (; n < values->count; n++) {
			values->data[n].entry = i;
		}
	}
	if (!values->count) {
		return;
	}
	snap->values = fh_snapshot_alloc(snap, sizeof(fh_value) * values->count);
	snap->value_count = values->count;
	for (i = 0; i < values->count; i++) {
		fh_value *from = &values->data[i], *to = &snap->values[i];
		ZVAL_DEREF(from->slot);
		*to = *from;
		to->owner = from->kind == FH_V_STATIC_PROP
			? (const void *) fh_map_class(ctx, (zend_class_entry *) from->owner)
			: (const void *) fh_map_function(ctx, (zend_function *) from->owner);
		if (fh_is_plain(from->slot)) {
			to->state = FH_V_DIRECT;
			to->slot = fh_snapshot_alloc(snap, sizeof(zval));
			ZVAL_COPY_VALUE(to->slot, from->slot);
			fh_copy_zval(ctx, to->slot);
		} else {
			to->state = FH_V_SHARED;
			to->slot = NULL;
			ZVAL_LONG(&to->shared, snap->shared_count++);
		}
	}
}

/* Second step: the rest. May run user code and make the snapshot known to others;
 * until it is done they see null. */
static void fh_snapshot_shared_values(fh_snapshot *snap, const zend_class_entry *ce, fh_values *values) {
	if (snap->shared_count) {
		fh_pending pending = { fh_saving, snap, ce };
		fh_statics *statics = pecalloc(1, sizeof(*statics) + sizeof(zval) * snap->shared_count, 1);
		uint32_t n = 0;
		statics->refs = 1;
		statics->snap = fh_snapshot_addref(snap);
		statics->count = snap->shared_count;
		fh_saving = &pending;
		for (uint32_t i = 0; i < values->count; i++) {
			if (snap->values[i].state == FH_V_SHARED) {
				zval value, *slot = values->data[i].slot;
				if (fh_value_save(&value, slot, true)) {
					ZVAL_COPY_VALUE(&statics->values[n], &value);
				}
				n++;
			}
		}
		fh_saving = pending.up;
		fh_statics_publish(statics);
	}
	free(values->data);
}

/* Which classes of the snapshot does this thread not have yet? */
static bool *fh_snapshot_missing(const fh_snapshot *snap) {
	if (!snap->value_count) {
		return NULL;
	}
	bool *missing = emalloc(sizeof(bool) * snap->count);
	for (uint32_t i = 0; i < snap->count; i++) {
		const zend_class_entry *known = zend_hash_find_ptr(EG(class_table), snap->classes[i].key);
		missing[i] = !known || !(known->ce_flags & ZEND_ACC_LINKED);
	}
	return missing;
}

/* Gives classes that were just declared their state. Frees missing. */
static void fh_snapshot_load_values(fh_copier *ctx, fh_snapshot *snap, bool *missing) {
	if (!missing) {
		return;
	}
	fh_statics *statics = snap->shared_count ? fh_statics_get(snap) : NULL;
	fh_pending pending = { fh_declaring, snap, NULL };
	bool owned = ctx->owned;
	fh_sandbox box;

	fh_declaring = &pending;
	ctx->owned = true;
	fh_sandbox_enter(&box);
	for (uint32_t i = 0; i < snap->value_count; i++) {
		fh_value value = snap->values[i];
		if (!missing[value.entry]) {
			continue;
		}
		if (value.state == FH_V_SHARED) {
			zval *shared = statics ? &statics->values[Z_LVAL(value.shared)] : NULL;
			if (shared && !Z_ISUNDEF_P(shared)) {
				ZVAL_COPY_VALUE(&value.shared, shared);
			} else {
				value.state = FH_V_LOST;
			}
		}
		fh_inherit_values(ctx, &value, 1);
	}
	fh_sandbox_leave(&box);
	ctx->owned = owned;
	fh_declaring = pending.up;
	if (statics) {
		fh_statics_release(statics);
	}
	efree(missing);
}
/* }}} */

/* {{{ snapshot API */

/* Fills the snapshot's class list from classes of the calling thread. */
static void fh_snapshot_classes(fh_copier *ctx, const fh_list *list) {
	fh_snapshot *snap = ctx->snap;

	fh_copy_classes(ctx, list->data, list->count);
	snap->count = list->count + ctx->extra.count;
	snap->classes = fh_snapshot_alloc(snap, sizeof(fh_entry) * MAX(snap->count, 1));
	for (uint32_t i = 0; i < snap->count; i++) {
		const fh_entry *from = i < list->count ? &list->data[i] : &ctx->extra.data[i - list->count];
		fh_entry *entry = &snap->classes[i];
		entry->key = fh_copy_string(ctx, from->key);
		entry->ce = fh_map_class(ctx, from->ce);
		entry->flags = entry->ce ? entry->ce->ce_flags : 0;
		entry->alias = from->alias;
		entry->own_key = false;
	}
}

fh_snapshot *fh_snapshot_class(zend_class_entry *ce) {
	for (const fh_pending *p = fh_saving; p; p = p->up) {
		if (p->ce == ce) {
			return fh_snapshot_addref(p->snap);
		}
	}

	fh_snapshot *snap = fh_snapshot_new();
	fh_copier ctx;
	fh_list list = {0};
	fh_values values = {0};

	fh_gather_class(&list, ce);
	fh_gather(&list, 0);

	fh_copier_init(&ctx, snap);
	ctx.src_arena = fh_script_arena();
	fh_snapshot_classes(&ctx, &list);
	fh_snapshot_plain_values(&ctx, &list, &values);
	fh_copier_destroy(&ctx);
	fh_list_free(&list);
	fh_snapshot_shared_values(snap, ce, &values);
	return snap;
}

const zend_class_entry *fh_snapshot_ce(const fh_snapshot *snap) {
	return snap->count ? snap->classes[snap->main].ce : NULL;
}

zend_class_entry *fh_snapshot_declare_class(fh_snapshot *snap) {
	zend_class_entry *ce;
	fh_copier ctx;

	if (!snap->count) {
		return NULL;
	}
	const fh_entry *main = &snap->classes[snap->main];
	ce = zend_hash_find_ptr(EG(class_table), main->key);
	if (ce && (ce->ce_flags & ZEND_ACC_LINKED)) {
		return ce;
	}

	zend_map_ptr_extend(snap->map_ptr_last);
	fh_copier_init(&ctx, NULL);
	ctx.strict = ctx.known = true;
	bool *missing = fh_snapshot_missing(snap);
	if (fh_copy_classes(&ctx, snap->classes, snap->count)) {
		ce = fh_map_class(&ctx, main->ce);
		fh_snapshot_load_values(&ctx, snap, missing);
	} else {
		ce = NULL;
		if (missing) {
			efree(missing);
		}
	}
	fh_copier_destroy(&ctx);
	return ce;
}

/*
 * Per request caches.
 *
 * FHG(copy_opcodes): body of a function -> snapshots made of it, or that it was
 * loaded from. The entry holds a reference to the body, so its address cannot be
 * reused while the entry exists.
 * FHG(copy_functions): snapshot -> loaded definition. The definition belongs to
 * EG(function_table), where it hides behind a key starting with NUL.
 */
typedef struct _fh_origin {
	struct _fh_origin *next;
	fh_snapshot *snap;
	zend_op_array body;
	zend_function *def;    /* definition in this thread, if loaded */
} fh_origin;

typedef struct {
	fh_snapshot *snap;
	zend_function *def;
	zend_string *key;
} fh_loaded;

#define FH_CODE_FLAGS(op_array) \
	((op_array)->fn_flags & ~(ZEND_ACC_HEAP_RT_CACHE | ZEND_ACC_IMMUTABLE | ZEND_ACC_CLOSURE | ZEND_ACC_PPP_MASK))

static fh_origin *fh_origin_find(const zend_op_array *op_array) {
	fh_origin *origin = zend_hash_index_find_ptr(&FHG(copy_opcodes), fh_ptr_key(op_array->opcodes));
	while (origin) {
		if (FH_CODE_FLAGS(&origin->body) == FH_CODE_FLAGS(op_array)
		 && zend_string_equals(origin->body.function_name, op_array->function_name)) {
			return origin;
		}
		origin = origin->next;
	}
	return NULL;
}

/* Takes over a reference to snap. */
static void fh_origin_add(const zend_op_array *op_array, fh_snapshot *snap, zend_function *def) {
	fh_origin *origin = emalloc(sizeof(*origin));
	origin->snap = snap;
	origin->def = def;
	origin->body = *op_array;
	origin->body.fn_flags &= ~ZEND_ACC_HEAP_RT_CACHE;
	function_add_ref((zend_function *) &origin->body);
	origin->next = zend_hash_index_find_ptr(&FHG(copy_opcodes), fh_ptr_key(op_array->opcodes));
	zend_hash_index_update_ptr(&FHG(copy_opcodes), fh_ptr_key(op_array->opcodes), origin);
}

static void fh_image_drop(fh_image *image);

static void fh_caches_clear(bool shutdown) {
	fh_origin *origin, *next;
	fh_loaded *loaded;

	ZEND_HASH_FOREACH_PTR(&FHG(copy_opcodes), origin) {
		for (; origin; origin = next) {
			next = origin->next;
			fh_snapshot_free(origin->snap);
			destroy_op_array(&origin->body);
			efree(origin);
		}
	} ZEND_HASH_FOREACH_END();
	zend_hash_clean(&FHG(copy_opcodes));
	ZEND_HASH_FOREACH_PTR(&FHG(copy_functions), loaded) {
		/* Closures of named functions use the definition's static variables. */
		if (!shutdown && !ZEND_MAP_PTR_GET(loaded->def->op_array.static_variables_ptr)) {
			zend_hash_del(EG(function_table), loaded->key);
		}
		zend_string_release(loaded->key);
		fh_snapshot_free(loaded->snap);
		efree(loaded);
	} ZEND_HASH_FOREACH_END();
	zend_hash_clean(&FHG(copy_functions));
}

void fh_copy_activate(void) {
	fh_saving = fh_declaring = NULL; /* after a bailout */
	fh_request_keeper = NULL;
	memset(&fh_request_image, 0, sizeof(fh_request_image));
	zend_hash_init(&FHG(copy_functions), 8, NULL, NULL, 0);
	zend_hash_init(&FHG(copy_opcodes), 8, NULL, NULL, 0);
}

/* Runs after the engine has shut down its object store. */
void fh_copy_deactivate(void) {
	if (fh_request_keeper) {
		efree(fh_request_keeper);
		fh_request_keeper = NULL;
	}
	fh_caches_clear(true);
	fh_image_drop(&fh_request_image);
	zend_hash_destroy(&FHG(copy_functions));
	zend_hash_destroy(&FHG(copy_opcodes));
}

fh_snapshot *fh_snapshot_function(const zend_op_array *op_array) {
	fh_origin *origin = fh_origin_find(op_array);
	if (origin) {
		return fh_snapshot_addref(origin->snap);
	}
	if (zend_hash_num_elements(&FHG(copy_opcodes)) >= FH_CACHE_LIMIT && !fh_saving && !fh_declaring) {
		fh_caches_clear(false);
	}

	fh_snapshot *snap = fh_snapshot_new();
	fh_copier ctx;
	fh_list list = {0};
	fh_values values = {0};
	fh_gather_op_array(&list, op_array);
	fh_gather(&list, 0);

	fh_copier_init(&ctx, snap);
	ctx.src_arena = fh_script_arena();
	fh_snapshot_classes(&ctx, &list);

	zend_op_array header = *op_array;
	header.fn_flags &= ~ZEND_ACC_IMMUTABLE;
	header.scope = NULL;
	header.prototype = NULL;
	header.prop_info = NULL;
	snap->function = (zend_op_array *) fh_copy_function(&ctx, (zend_function *) &header);
	fh_snapshot_plain_values(&ctx, &list, &values);
	fh_copier_destroy(&ctx);
	fh_list_free(&list);

	/* The values may contain this very closure. */
	fh_origin_add(op_array, fh_snapshot_addref(snap), NULL);
	fh_snapshot_shared_values(snap, NULL, &values);
	return snap;
}

zend_function *fh_snapshot_load_function(fh_snapshot *snap) {
	static _Atomic uint64_t counter;
	fh_loaded *loaded = zend_hash_index_find_ptr(&FHG(copy_functions), fh_ptr_key(snap));
	if (EXPECTED(loaded)) {
		return loaded->def;
	}
	if (!snap->function->refcount) {
		/* Different threads make different snapshots of the same shared code. */
		fh_origin *origin = fh_origin_find(snap->function);
		if (origin && origin->def) {
			return origin->def;
		}
	}
	if (zend_hash_num_elements(&FHG(copy_functions)) >= FH_CACHE_LIMIT && !fh_saving && !fh_declaring) {
		fh_caches_clear(false);
	}

	fh_copier ctx;
	zend_map_ptr_extend(snap->map_ptr_last);
	fh_copier_init(&ctx, NULL);
	ctx.known = true;
	bool *missing = fh_snapshot_missing(snap);
	fh_copy_classes(&ctx, snap->classes, snap->count);
	ctx.owned = true;
	zend_function *def = fh_copy_function(&ctx, (zend_function *) snap->function);

	loaded = emalloc(sizeof(*loaded));
	loaded->snap = fh_snapshot_addref(snap);
	loaded->def = def;
	loaded->key = zend_strpprintf(0, "%c%s%" PRIu64, '\0', &FH_KEY_PREFIX[1], atomic_fetch_add(&counter, 1));
	zend_hash_add_new_ptr(EG(function_table), loaded->key, def);
	zend_hash_index_add_new_ptr(&FHG(copy_functions), fh_ptr_key(snap), loaded);
	fh_origin_add(&def->op_array, fh_snapshot_addref(snap), def);
	fh_snapshot_load_values(&ctx, snap, missing);
	fh_copier_destroy(&ctx);
	return def;
}
/* }}} */

/* {{{ context: what the creator hands over */

struct _fh_source {
	zend_long options;
	/* structures of the creator */
	HashTable *class_table, *function_table, *included_files, *ini, *class_info;
	uint32_t first_class, first_function;
	size_t map_ptr_last;
	zend_arena *script_arena;
	bool std_streams[3];
	fh_image *image;       /* NULL if classes and functions have to be copied */
	/* must_have and what it depends on; everything if classes are inherited */
	fh_list classes;
	fh_values values;
};

static const char *const fh_std_names[3] = { "STDIN", "STDOUT", "STDERR" };
static const char *const fh_std_uris[3] = { "php://stdin", "php://stdout", "php://stderr" };

static zend_always_inline bool fh_private_key(const zend_string *key) {
	return ZSTR_LEN(key) >= sizeof(FH_KEY_PREFIX) - 1
		&& memcmp(ZSTR_VAL(key), FH_KEY_PREFIX, sizeof(FH_KEY_PREFIX) - 1) == 0;
}

/* Classes in the middle of being linked are of no use to anybody else. */
static bool fh_class_is_usable(const zend_string *key, const zend_class_entry *ce) {
	if (ce->ce_flags & ZEND_ACC_LINKED) {
		return true;
	}
	return ce->type == ZEND_USER_CLASS
		&& !(ce->ce_flags & (ZEND_ACC_RESOLVED_PARENT | ZEND_ACC_RESOLVED_INTERFACES | ZEND_ACC_NEARLY_LINKED | ZEND_ACC_UNRESOLVED_VARIANCE))
		&& memchr(ZSTR_VAL(key), 0, ZSTR_LEN(key));
}

/* {{{ image */
static void fh_image_drop(fh_image *image) {
	if (image->map.slots) {
		efree(image->map.slots);
	}
	if (image->functions) {
		efree(image->functions);
	}
	fh_list_free(&image->classes);
	if (image->snap) {
		fh_snapshot_free(image->snap);
	}
	fh_snapshot *base = image->base;
	memset(image, 0, sizeof(*image));
	image->base = base;
}

void fh_copy_finish(void) {
	if (fh_request_image.base) {
		fh_snapshot_free(fh_request_image.base);
		fh_request_image.base = NULL;
	}
}

/* The next function to transfer, starting with number *i of the table. */
static const Bucket *fh_next_function(const HashTable *table, uint32_t *i) {
	while (*i < table->nNumUsed) {
		const Bucket *p = &table->arData[(*i)++];
		if (Z_TYPE(p->val) != IS_UNDEF && !fh_private_key(p->key)) {
			return p;
		}
	}
	return NULL;
}

static const Bucket *fh_next_class(const HashTable *table, uint32_t *i) {
	while (*i < table->nNumUsed) {
		const Bucket *p = &table->arData[(*i)++];
		if (Z_TYPE(p->val) != IS_UNDEF && (((zend_class_entry *) Z_PTR(p->val))->ce_flags & ZEND_ACC_LINKED)) {
			return p;
		}
	}
	return NULL;
}

/* Do the tables of this thread still contain what the image was made of? Nothing is
 * ever changed in a function, and in a class only what goes along with its flags. */
static bool fh_image_is_current(const fh_image *image) {
	const fh_snapshot *snap = image->snap;
	const fh_entry *entry = image->inherited ? snap->classes : image->classes.data;
	const fh_entry *end = entry + (image->inherited ? snap->count : image->classes.count);
	const fh_named *named = image->inherited ? snap->functions : image->functions;
	const fh_named *last = named + snap->function_count;
	const Bucket *p;
	uint32_t i = EG(persistent_classes_count);

	while ((p = fh_next_class(EG(class_table), &i))) {
		const zend_class_entry *ce = Z_PTR(p->val);
		if (entry == end || entry->key != p->key || entry->ce != ce || entry->flags != ce->ce_flags) {
			return false;
		}
		entry++;
	}
	i = EG(persistent_functions_count);
	while ((p = fh_next_function(EG(function_table), &i))) {
		if (named == last || named->key != p->key || named->fn != Z_PTR(p->val)) {
			return false;
		}
		named++;
	}
	return entry == end && named == last;
}

static void fh_image_make(fh_image *image) {
	fh_copier ctx;
	const Bucket *p;
	uint32_t i = EG(persistent_classes_count), n = 0;

	fh_image_drop(image);
	image->snap = fh_snapshot_new();
	image->snap->map_ptr_first = image->snap->map_ptr_last;
	fh_copier_init(&ctx, image->snap);
	ctx.shared = true;

	while ((p = fh_next_class(EG(class_table), &i))) {
		fh_list_add(&image->classes, p->key, Z_PTR(p->val), Z_TYPE(p->val) == IS_ALIAS_PTR);
	}
	fh_snapshot_classes(&ctx, &image->classes);

	uint32_t count = EG(function_table)->nNumUsed - EG(persistent_functions_count);
	image->functions = safe_emalloc(count, sizeof(fh_named), sizeof(fh_named));
	image->snap->functions = fh_snapshot_alloc(image->snap, sizeof(fh_named) * MAX(count, 1));
	i = EG(persistent_functions_count);
	while ((p = fh_next_function(EG(function_table), &i))) {
		image->functions[n].key = p->key;
		image->functions[n].fn = Z_PTR(p->val);
		image->snap->functions[n].key = fh_copy_string(&ctx, p->key);
		image->snap->functions[n].fn = fh_copy_function(&ctx, Z_PTR(p->val));
		n++;
	}
	image->snap->function_count = n;

	image->map = ctx.map;
	memset(&ctx.map, 0, sizeof(ctx.map));
	fh_copier_destroy(&ctx);
}

/* The image to hand over with these options, if there can be one. */
static fh_image *fh_image_for(zend_long options) {
	const zend_long needed = FH_INHERIT_CLASSES | FH_INHERIT_FUNCTIONS | FH_INHERIT_CONSTANTS | FH_INHERIT_COMMENTS;
	fh_image *image = &fh_request_image;

	/* With OPcache the map_ptr table grows for all threads at once, and we cannot
	 * reserve a part of it. Observers want a cache for every method of an enum. */
	if ((options & needed) != needed || fh_has_shm() || zend_internal_run_time_cache_reserved_size()) {
		return NULL;
	}
	if (!image->snap || !fh_image_is_current(image)) {
		fh_image_make(image);
	}
	return image;
}

/* Puts the creator's image into the tables of a new thread. */
static void fh_image_inherit(const fh_image *from) {
	fh_snapshot *snap = from->snap;
	zval z;

	fh_request_image.snap = fh_snapshot_addref(snap);
	fh_request_image.base = fh_snapshot_addref(snap);
	fh_request_image.inherited = true;
	zend_map_ptr_extend(snap->map_ptr_last);
	zend_hash_extend(EG(class_table), EG(class_table)->nNumUsed + snap->count, 0);
	for (uint32_t i = 0; i < snap->count; i++) {
		const fh_entry *entry = &snap->classes[i];
		if (entry->alias) {
			ZVAL_ALIAS_PTR(&z, entry->ce);
		} else {
			ZVAL_PTR(&z, entry->ce);
		}
		zend_hash_add(EG(class_table), entry->key, &z);
	}
	zend_hash_extend(EG(function_table), EG(function_table)->nNumUsed + snap->function_count, 0);
	for (uint32_t i = 0; i < snap->function_count; i++) {
		zend_hash_add_ptr(EG(function_table), snap->functions[i].key, snap->functions[i].fn);
	}
}
/* }}} */

static zval *fh_source_slot(const fh_value *value) {
	zval *z = value->slot;
	if (value->kind == FH_V_GLOBAL) {
		/* The symbol table may have been resized since. */
		z = zend_hash_find(&EG(symbol_table), value->key);
		if (z && Z_TYPE_P(z) == IS_INDIRECT) {
			z = Z_INDIRECT_P(z);
		}
		if (!z) {
			return NULL;
		}
	}
	ZVAL_DEREF(z);
	return z;
}

fh_source *fh_source_capture(zend_long options, zend_class_entry *must_have) {
	fh_source *src = pecalloc(1, sizeof(*src), 1);
	Bucket *p;
	uint32_t i;

	src->options = options;
	src->first_class = EG(persistent_classes_count);
	src->first_function = EG(persistent_functions_count);

	/* 1. Note where values are. */
	if (options & FH_INHERIT_CLASSES) {
		for (i = src->first_class; i < EG(class_table)->nNumUsed; i++) {
			p = &EG(class_table)->arData[i];
			if (Z_TYPE(p->val) == IS_PTR) {
				fh_values_add_class(&src->values, Z_PTR(p->val));
			}
		}
	} else {
		fh_gather_class(&src->classes, must_have);
		if (options & FH_INHERIT_FUNCTIONS) {
			for (i = src->first_function; i < EG(function_table)->nNumUsed; i++) {
				p = &EG(function_table)->arData[i];
				if (Z_TYPE(p->val) != IS_UNDEF) {
					fh_gather_op_array(&src->classes, Z_PTR(p->val));
				}
			}
		}
		fh_gather(&src->classes, 0);
		for (i = 0; i < src->classes.count; i++) {
			fh_values_add_class(&src->values, src->classes.data[i].ce);
		}
	}
	if (options & FH_INHERIT_FUNCTIONS) {
		for (i = src->first_function; i < EG(function_table)->nNumUsed; i++) {
			p = &EG(function_table)->arData[i];
			if (Z_TYPE(p->val) != IS_UNDEF && !fh_private_key(p->key)) {
				fh_values_add_static_vars(&src->values, Z_PTR(p->val));
			}
		}
	}
	if (options & FH_INHERIT_CONSTANTS) {
		for (i = EG(persistent_constants_count); i < EG(zend_constants)->nNumUsed; i++) {
			p = &EG(zend_constants)->arData[i];
			zend_constant *c = Z_PTR(p->val);
			if (Z_TYPE(p->val) == IS_UNDEF) {
				continue;
			}
			if (Z_TYPE(c->value) == IS_RESOURCE) {
				for (int fd = 0; fd < 3; fd++) {
					src->std_streams[fd] |= zend_string_equals_cstr(p->key, fh_std_names[fd], strlen(fh_std_names[fd]));
				}
			} else if (ZEND_CONSTANT_MODULE_NUMBER(c) == PHP_USER_CONSTANT) {
				fh_values_add(&src->values, FH_V_CONSTANT, c, &c->value)->key = p->key;
			}
		}
	}
	if (options & FH_ALLOW_GLOBALS) {
		zend_string *key;
		ZEND_HASH_FOREACH_STR_KEY(&EG(symbol_table), key) {
			if (key) {
				fh_values_add(&src->values, FH_V_GLOBAL, NULL, NULL)->key = zend_string_copy(key);
			}
		} ZEND_HASH_FOREACH_END();
	}

	/* 2. Values with identity or behaviour have to be converted by their owner.
	 * This may run user code, such as __serialize(). */
	for (i = 0; i < src->values.count; i++) {
		fh_value *value = &src->values.data[i];
		zval *z = fh_source_slot(value);
		if (z && !fh_is_plain(z)) {
			value->state = fh_value_save(&value->shared, z, true) ? FH_V_SHARED : FH_V_LOST;
		}
	}

	/* 3. From here on nothing in this thread changes until inherit() is done. */
	for (i = 0; i < src->values.count; i++) {
		fh_value *value = &src->values.data[i];
		if (value->state == FH_V_PENDING) {
			value->slot = fh_source_slot(value);
			value->state = value->slot && fh_is_plain(value->slot) ? FH_V_DIRECT : FH_V_LOST;
		}
	}
	src->image = fh_image_for(options);
	src->class_table = EG(class_table);
	src->function_table = EG(function_table);
	src->included_files = &EG(included_files);
	src->ini = EG(modified_ini_directives);
	src->class_info = &FHG(class_info);
	src->map_ptr_last = CG(map_ptr_last);
	src->script_arena = fh_script_arena();
	return src;
}

void fh_source_free(fh_source *src) {
	for (uint32_t i = 0; i < src->values.count; i++) {
		if (src->values.data[i].state == FH_V_SHARED) {
			fh_value_free(&src->values.data[i].shared);
		}
		if (src->values.data[i].kind == FH_V_GLOBAL) {
			zend_string_release(src->values.data[i].key);
		}
	}
	free(src->values.data);
	fh_list_free(&src->classes);
	free(src);
}
/* }}} */

/* {{{ context: what the new thread makes of it */
static void fh_inherit_ini(fh_source *src) {
	zend_ini_entry *from, *to;

	if (!src->ini) {
		return;
	}
	ZEND_HASH_MAP_FOREACH_PTR(src->ini, from) {
		to = zend_hash_find_ptr(EG(ini_directives), from->name);
		if (!to || (from->value == to->value)
		 || (from->value && to->value && zend_string_equals(from->value, to->value))) {
			continue;
		}
		zend_string *value = from->value
			? zend_string_init(ZSTR_VAL(from->value), ZSTR_LEN(from->value), 0)
			: ZSTR_EMPTY_ALLOC();
		/* The creator already passed the checks for changes at runtime. */
		uint8_t modifiable = to->modifiable;
		zend_alter_ini_entry_ex(to->name, value, ZEND_INI_USER, ZEND_INI_STAGE_ACTIVATE, true);
		to->modifiable = modifiable;
		zend_string_release(value);
	} ZEND_HASH_FOREACH_END();
}

static void fh_disable_headers(void) {
	static const char *const settings[][2] = {
		{ "session.cache_limiter", "nocache" },
		{ "session.use_cookies", "0" },
	};
	for (size_t i = 0; i < sizeof(settings) / sizeof(settings[0]); i++) {
		zend_ini_entry *ini = zend_hash_str_find_ptr(EG(ini_directives), settings[i][0], strlen(settings[i][0]));
		if (ini) {
			zend_alter_ini_entry_chars(ini->name, settings[i][1], strlen(settings[i][1]), ZEND_INI_USER, ZEND_INI_STAGE_ACTIVATE);
		}
	}
	SG(headers_sent) = 1;
	SG(request_info).no_headers = 1;
}

static void fh_inherit_std_streams(fh_source *src) {
	for (int fd = 0; fd < 3; fd++) {
		zend_constant c;
		if (!src->std_streams[fd] || zend_hash_str_exists(EG(zend_constants), fh_std_names[fd], strlen(fh_std_names[fd]))) {
			continue;
		}
		php_stream *stream = php_stream_fopen_from_fd(fd, fd ? "wb" : "rb", NULL);
		if (!stream) {
			continue;
		}
		/* The descriptors belong to the process, not to this thread. */
		stream->flags |= PHP_STREAM_FLAG_NO_RSCR_DTOR_CLOSE | PHP_STREAM_FLAG_NO_FCLOSE;
		if (!stream->orig_path) {
			stream->orig_path = estrdup(fh_std_uris[fd]);
		}
		php_stream_to_zval(stream, &c.value);
		ZEND_CONSTANT_SET_FLAGS(&c, 0, 0);
		c.name = zend_string_init(fh_std_names[fd], strlen(fh_std_names[fd]), 0);
		zend_register_constant(&c);
	}
}

static void fh_inherit_functions(fh_copier *ctx, const fh_source *src) {
	const HashTable *from = src->function_table;

	zend_hash_extend(EG(function_table), EG(function_table)->nNumUsed + (from->nNumUsed - src->first_function), 0);
	for (uint32_t i = src->first_function; i < from->nNumUsed; i++) {
		const Bucket *p = &from->arData[i];
		if (Z_TYPE(p->val) == IS_UNDEF || fh_private_key(p->key) || zend_hash_exists(EG(function_table), p->key)) {
			continue;
		}
		zend_function *fn = fh_copy_function(ctx, Z_PTR(p->val));
		zend_hash_add_new_ptr(EG(function_table), fh_copy_string(ctx, p->key), fn);
	}
}

void fh_context_inherit(fh_source *src) {
	fh_copier ctx;

	fh_copier_init(&ctx, NULL);
	ctx.comments = (src->options & FH_INHERIT_COMMENTS) != 0;
	ctx.src_arena = src->script_arena;
	if (ctx.ce_cache) {
		/* The engine only recycles CE cache slots at the end of a request that
		 * has interned strings of its own. */
		zend_string_release(zend_new_interned_string(zend_string_init(ZEND_STRL("fhreads\0request"), 0)));
	}

	if (src->options & FH_INHERIT_INI) {
		fh_inherit_ini(src);
	}
	if (!(src->options & FH_ALLOW_HEADERS)) {
		fh_disable_headers();
	}

	/* Its slots must be free, whatever extensions did when the request started. */
	bool image = src->image && CG(map_ptr_last) <= src->image->snap->map_ptr_first;
	if (image) {
		ctx.image = src->image;
		fh_image_inherit(src->image);
	} else {
		zend_map_ptr_extend(src->map_ptr_last);
	}
	if (src->options & FH_INHERIT_CLASSES) {
		const HashTable *from = src->class_table;
		uint32_t count = 0;
		fh_entry *classes = safe_emalloc(from->nNumUsed - src->first_class, sizeof(fh_entry), sizeof(fh_entry));
		for (uint32_t i = src->first_class; i < from->nNumUsed; i++) {
			const Bucket *p = &from->arData[i];
			if (Z_TYPE(p->val) != IS_UNDEF && fh_class_is_usable(p->key, Z_PTR(p->val))
			 && !(image && (((zend_class_entry *) Z_PTR(p->val))->ce_flags & ZEND_ACC_LINKED))) {
				classes[count].key = p->key;
				classes[count].ce = Z_PTR(p->val);
				classes[count++].alias = Z_TYPE(p->val) == IS_ALIAS_PTR;
			}
		}
		fh_copy_classes(&ctx, classes, count);
		efree(classes);
	} else {
		fh_copy_classes(&ctx, src->classes.data, src->classes.count);
	}
	if ((src->options & FH_INHERIT_FUNCTIONS) && !image) {
		fh_inherit_functions(&ctx, src);
	}
	if (src->options & FH_INHERIT_INCLUDES) {
		zend_string *file;
		zend_hash_extend(&EG(included_files), zend_hash_num_elements(&EG(included_files)) + zend_hash_num_elements(src->included_files), 0);
		ZEND_HASH_MAP_FOREACH_STR_KEY(src->included_files, file) {
			zend_hash_add_empty_element(&EG(included_files), fh_copy_string(&ctx, file));
		} ZEND_HASH_FOREACH_END();
	}

	/* Both threads have to agree on the identity of shared objects' classes. */
	zend_ulong key;
	fh_class *cls;
	ZEND_HASH_FOREACH_NUM_KEY_PTR(src->class_info, key, cls) {
		zend_class_entry *ce = (zend_class_entry *) (uintptr_t) (key << 3);
		if (ce->type == ZEND_USER_CLASS) {
			zend_class_entry *copy = fh_map_class(&ctx, ce);
			if (copy && (copy != ce || (src->options & FH_INHERIT_CLASSES) || fh_list_has(&src->classes, ce))) {
				fh_class_associate(copy, cls);
			}
		}
	} ZEND_HASH_FOREACH_END();

	/* Values last: loading them may need any of the above, or run user code. */
	fh_sandbox box;
	fh_sandbox_enter(&box);
	ctx.owned = true;
	if (src->options & FH_INHERIT_CONSTANTS) {
		fh_inherit_std_streams(src);
	}
	fh_inherit_values(&ctx, src->values.data, src->values.count);
	fh_sandbox_leave(&box);
	fh_copier_destroy(&ctx);
}
/* }}} */
