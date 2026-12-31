#ifndef EMELA_RT_H
#define EMELA_RT_H
#include <assert.h>
#include <float.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
/* GCC 16 ignores the pragma. Its strict -std=c11 mode is required. */
#if !defined(__GNUC__) || defined(__clang__)
#pragma STDC FP_CONTRACT OFF
#endif
#if defined(__GNUC__) || defined(__clang__)
#define EM_NOINLINE __attribute__((noinline))
#else
#define EM_NOINLINE
#endif

typedef uint8_t Bool;
typedef uint8_t Enum;
static inline _Bool em_export_bool(Bool x) { return (_Bool)x; }
static inline Bool em_import_bool(_Bool x) { return (Bool)x; }

typedef enum { RECORD, FLAT, CYCLIC } RcShape;
struct Hdr {
    size_t rc, borrows;
    uint8_t alloc_class;
    RcShape shape;
    struct Hdr *next;
};
#if SIZE_MAX > 0xffffffffu
_Static_assert(sizeof(struct Hdr) == 32, "Hdr must be 32 bytes on 64-bit ABI");
#endif
typedef struct Record {
    struct Hdr h;
    unsigned layout;
    struct Hdr *field, *inherited;
} Record;

#if defined(EMELA_LEAK_CHECK) && EMELA_LEAK_CHECK
static _Atomic size_t em_live;
#endif
static inline void *em_alloc(size_t bytes) {
    void *p = malloc(bytes);
    if (!p) abort();
#if defined(EMELA_LEAK_CHECK) && EMELA_LEAK_CHECK
    ++em_live;
#endif
    return p;
}
static inline struct Hdr *em_dup(struct Hdr *p) {
    if (p) {
        if (p->shape == CYCLIC || p->rc == 0 || p->rc == SIZE_MAX) abort();
        ++p->rc;
    }
    return p;
}
static inline void em_release(struct Hdr **head, struct Hdr *p) {
    if (!p) return;
    if (p->shape == CYCLIC || p->rc == 0) abort();
    if (--p->rc == 0) {
        if (p->borrows) abort();
        p->next = *head;
        *head = p;
    }
}
static inline void em_drop(struct Hdr *p) {
    struct Hdr *head = NULL;
    em_release(&head, p);
    while (head) {
        struct Hdr *dead = head;
        head = dead->next;
        if (dead->shape == CYCLIC) abort();
        if (dead->shape == RECORD) {
            Record *r = (Record *)dead;
            em_release(&head, r->field);
            em_release(&head, r->inherited);
        }
#if defined(EMELA_LEAK_CHECK) && EMELA_LEAK_CHECK
        if (!em_live) abort();
        --em_live;
#endif
        free(dead);
    }
}
static inline Record *em_record(unsigned layout, uint8_t cls,
                                struct Hdr *field, struct Hdr *keep) {
    if ((field && field->shape == CYCLIC) || (keep && keep->shape == CYCLIC)) abort();
    Record *r = em_alloc(sizeof *r);
    *r = (Record){{1, 0, cls, RECORD, NULL}, layout, field, keep};
    return r;
}
typedef enum { Reject, Fields, Reuse, Fresh } Update;
/* Fresh leaves the source owned by the caller. Reject consumes nothing. */
static inline Update em_update(Record *r, unsigned layout, uint8_t cls,
                               struct Hdr *value, Record **out) {
    if (!r || r->h.shape != RECORD) abort();
    if (value && value->shape == CYCLIC) abort();
    if (r->h.rc == 0) return Reject;
    if (r->h.rc != 1 || r->h.borrows || r->h.alloc_class != cls) {
        *out = em_record(layout, cls, value, em_dup(r->inherited));
        return Fresh;
    }
    struct Hdr *old = r->field;
    Update action = r->layout == layout ? Fields : Reuse;
    if (action == Fields) r->field = value;
    else *r = (Record){r->h, layout, value, r->inherited};
    em_drop(old);
    *out = r;
    return action;
}

typedef union {
    struct { uint8_t tag, bytes[23]; } Inline;
    struct { uint8_t tag; struct Hdr *owner; size_t offset; } Heap;
} InlineSSO;
_Static_assert(sizeof(InlineSSO) == 24, "SSO ABI");
enum { EM_HEAP = 24 };
static inline InlineSSO em_sso_dup(InlineSSO s) {
    if (s.Inline.tag > EM_HEAP) abort();
    if (s.Inline.tag == EM_HEAP) em_dup(s.Heap.owner);
    return s;
}
static inline void em_sso_drop(InlineSSO s) {
    if (s.Inline.tag > EM_HEAP) abort();
    if (s.Inline.tag == EM_HEAP) em_drop(s.Heap.owner);
}

#define EM_FLAT(name, T, width)                                           \
    _Static_assert(sizeof(T) == width, "element width");                    \
    typedef struct { struct Hdr h; size_t size; T data[]; } FlatArray_##name; \
    static inline FlatArray_##name *em_new_##name(size_t n) {              \
        if (n > (SIZE_MAX - sizeof(FlatArray_##name)) / sizeof(T)) return NULL; \
        FlatArray_##name *a = em_alloc(sizeof *a + n * sizeof(T));         \
        a->h = (struct Hdr){1, 0, 0, FLAT, NULL};                            \
        a->size = n;                                                      \
        return a;                                                         \
    }                                                                     \
    static inline T *em_at_##name(FlatArray_##name *a, size_t i) {         \
        return i < a->size ? &a->data[i] : NULL;                          \
    }
EM_FLAT(u8, uint8_t, 1)
EM_FLAT(i32, int32_t, 4)
EM_FLAT(u32, uint32_t, 4)
EM_FLAT(i64, int64_t, 8)
EM_FLAT(u64, uint64_t, 8)
EM_FLAT(f64, double, 8)
#undef EM_FLAT

typedef struct {
    FlatArray_u8 *owner;
    size_t off, len;
    const uint8_t *ptr;
} BytesBorrowSlice;
static inline size_t em_clamp(int64_t x, size_t n) {
    return x <= 0 ? 0 : (uint64_t)x > n ? n : (size_t)x;
}
static inline BytesBorrowSlice em_slice(FlatArray_u8 *a, int64_t lo, int64_t hi) {
    if (!a || !a->h.rc) abort();
    size_t l = em_clamp(lo, a->size), h = em_clamp(hi, a->size);
    size_t len = h > l ? h - l : 0;
    if (a->h.borrows == SIZE_MAX) abort();
    ++a->h.borrows;
    return (BytesBorrowSlice){a, l, len, len ? a->data + l : NULL};
}
static inline void em_end_slice(BytesBorrowSlice *s) {
    if (!s || !s->owner || !s->owner->h.borrows) abort();
    --s->owner->h.borrows;
    *s = (BytesBorrowSlice){0};
}
static inline void em_copy(void *dst, const void *src, size_t n) {
    if (n) memcpy(dst, src, n);
}
static inline int em_compare(const void *a, const void *b, size_t n) {
    return n ? memcmp(a, b, n) : 0;
}
static inline void em_fill(void *dst, int c, size_t n) {
    if (n) memset(dst, c, n);
}
static inline const void *em_scan(const void *a, int c, size_t n) {
    return n ? memchr(a, c, n) : NULL;
}

typedef enum { Left, ArithRight, LogicalRight } ShiftKind;
/* Shifts take and return bit patterns. No signed right shift or narrowing. */
#define EM_INT(W, S, U, MINIMUM)                                         \
    static inline S em_sdiv##W(S a, S b, Bool *defect) {                  \
        *defect = b == 0;                                                \
        if (!b) return 0;                                                \
        return a == MINIMUM && b == -1 ? MINIMUM : a / b;                \
    }                                                                    \
    static inline S em_srem##W(S a, S b, Bool *defect) {                  \
        *defect = b == 0;                                                \
        return !b || (a == MINIMUM && b == -1) ? 0 : a % b;              \
    }                                                                    \
    static inline U em_udiv##W(U a, U b, Bool *defect) {                  \
        *defect = b == 0;                                                \
        return b ? a / b : 0;                                            \
    }                                                                    \
    static inline U em_urem##W(U a, U b, Bool *defect) {                  \
        *defect = b == 0;                                                \
        return b ? a % b : 0;                                            \
    }                                                                    \
    static inline U em_shift##W(U bits, int64_t n, ShiftKind k, Bool *d) { \
        *d = n < 0;                                                      \
        if (*d) return 0;                                                \
        if (!n) return bits;                                             \
        U fill = k == ArithRight && (bits >> (W-1)) ? (U)-1 : 0;         \
        if (n >= W) return fill;                                         \
        if (k == Left) return (U)((uintmax_t)bits << n);                 \
        return (U)((bits >> n) | ((uintmax_t)fill << (W-n)));            \
    }
EM_INT(32, int32_t, uint32_t, INT32_MIN)
EM_INT(64, int64_t, uint64_t, INT64_MIN)
#undef EM_INT

static inline uint8_t em_trunc8(uint64_t bits) {
    return (uint8_t)(bits & UINT8_MAX);
}
static inline uint8_t em_shift8(uint8_t bits, int64_t n, ShiftKind k, Bool *d) {
    *d = n < 0 || (k != Left && k != LogicalRight);
    if (*d || n >= 8) return 0;
    return em_trunc8(k == Left ? (uint32_t)bits << n : (uint32_t)bits >> n);
}

typedef struct { uint32_t record_id, generation; } HostTask;
static inline Bool em_advance(HostTask *task, unsigned width) {
    if (width != 32 && width != 64) return 0;
    uint32_t last = width == 64 ? UINT32_MAX : 4095;
    if (task->generation > last) return 0;
    task->generation = task->generation == last ? 0 : task->generation + 1;
    return 1;
}
typedef enum {
    ExternalFnBody, EmelaRunning, InsideOnCancel, ForeignThread,
    TimerCallback, ReadableCallback, WritableCallback, BeforeLaunch, AfterLaunch
} ReadyContext;
typedef enum { AbortHostApiViolation, LegalReenter, ReturnFalse } ReadyOutcome;
static inline ReadyOutcome em_run_ready(ReadyContext ctx) {
    switch (ctx) {
    case TimerCallback: case ReadableCallback: case WritableCallback:
        return LegalReenter;
    case BeforeLaunch: case AfterLaunch:
        return ReturnFalse;
    default:
        return AbortHostApiViolation;
    }
}

_Static_assert(FLT_RADIX == 2 && DBL_MANT_DIG == 53 && DBL_MAX_EXP == 1024
               && DBL_MIN_EXP == -1021, "binary64 required");
static inline double em_reduce(const double *restrict base, size_t n) {
    double sum = 0;
    for (size_t i = 0; i < n; ++i) sum = (double)(sum + base[i]);
    return sum;
}
#endif
