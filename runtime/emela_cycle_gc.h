#ifndef EMELA_CYCLE_GC_H
#define EMELA_CYCLE_GC_H

#if !defined(_POSIX_C_SOURCE) || _POSIX_C_SOURCE < 200809L
#undef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

#include "emela_rt.h"
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#if !defined(CLOCK_MONOTONIC)
#error "emela_cycle_gc.h requires POSIX.1-2008; emits this diagnostic when CLOCK_MONOTONIC is undefined after <time.h>"
#endif

/*
 * Clean-room C11 + POSIX.1-2008 Partial Mark-and-Sweep cycle collector for Emela IR v2.
 *
 * Compilation & ABI requirements:
 * - Strict ISO C11 (`-std=c11`) with POSIX.1-2008 (`-D_POSIX_C_SOURCE=200809L -pthread`),
 *   `<stdatomic.h>`, 64-bit ABI, and all-bits-zero NULL pointer representation.
 * - `#error` is emitted if `CLOCK_MONOTONIC` is not defined after `<time.h>`.
 *
 * Public API:
 * - Lifecycle: `em_cyc_gc_init`, `em_cyc_gc_destroy`
 * - Allocation/RC/Borrow: `em_cyc_alloc`, `em_cyc_alloc_typed`, `em_cyc_retain`,
 *   `em_cyc_release`, `em_cyc_set_edge`, `em_cyc_set_acyclic`,
 *   `em_cyc_borrow_begin`, `em_cyc_borrow_end`
 * - Collection & Worker: `em_cyc_collect_sync`, `em_cyc_start_worker`,
 *   `em_cyc_begin_async`, `em_cyc_poll_commit`, `em_cyc_wait_and_commit`,
 *   `em_cyc_stop_worker`
 * - Snapshot analysis: `em_cyc_analyze_snapshot`, `em_cyc_hints_free`
 * All other `em_cyc_*` functions are internal helpers (not part of the public API).
 *
 * Design & Contracts:
 * - Acyclic values (RECORD, FLAT, InlineSSO) never register here and keep
 *   their zero-overhead fast path untouched.
 * - Only cyclic-capable objects (EmCycleNode, shape == CYCLIC) use this
 *   collector. All mutator RC and mutation-epoch updates are non-atomic.
 * - Single-GC ownership: each EmCycleNode records its owning `EmCycleGC *owner`;
 *   cross-GC calls abort before mutating state.
 * - Non-reentrant dispose contract: `on_dispose` callbacks must NOT call any
 *   `em_cyc_*` API on the owning `EmCycleGC` (including `em_cyc_gc_init` on the
 *   currently disposing GC, across nested disposes or translation units);
 *   violations abort immediately via `in_dispose` and a cross-TU thread-local
 *   `EmCycDisposeFrame` stack (weak definition on GCC/Clang; define
 *   `EMELA_CYCLE_GC_MULTI_TU` everywhere and `EMELA_CYCLE_GC_IMPLEMENTATION`
 *   in one translation unit on other ISO C11 toolchains).
 * - `em_cyc_collect_sync` processes only the current purple buffer and does NOT
 *   wait for an in-flight async worker job.
 * - `em_cyc_begin_async` returns `false` if the worker is not started, a job is
 *   already in flight, or the purple buffer is empty.
 * - Lifecycle: `em_cyc_gc_init` -> optional `em_cyc_start_worker` -> release all
 *   local handles and end all active borrows -> `em_cyc_gc_destroy` (stops worker,
 *   commits any in-flight job, drains remaining purple candidates, and aborts if
 *   `live_len != 0`).
 * - In concurrent mode, the mutator extracts a flat, pointer-free closed
 *   subgraph snapshot (node_id, mut_epoch, rc, borrows, dense edge indices).
 *   A persistent background pthread runs trial-deletion exclusively on that
 *   private snapshot (zero live-heap reads -> TSan-clean, zero UB).
 * - At a mutator safepoint (em_cyc_poll_commit / em_cyc_wait_and_commit),
 *   each candidate white weakly-connected component is re-validated via an
 *   O(1) live-ID hash table lookup (ABA-proof against malloc reuse) checking
 *   node_id liveness, mut_epoch equality, rc equality, and borrows == 0.
 *   Components invalidated by concurrent mutation are skipped and their
 *   still-live members re-buffered as purple.
 * - `mut_epoch` and `next_id` abort on 64-bit overflow instead of wrapping.
 */

struct EmCycleGC;
struct EmCycleNode;
typedef void (*EmCycleDisposeFn)(struct EmCycleNode *self, void *user);

typedef struct EmCycleNode {
    struct Hdr h;
    struct EmCycleGC *owner;
    uint64_t node_id;
    uint64_t mut_epoch;
    uint32_t purple_index;
    uint32_t visit_gen;
    uint32_t snap_idx;
    uint32_t n_cyclic;
    uint32_t n_acyclic;
    bool dying;
    struct EmCycleNode **cyclic_edges;
    struct Hdr **acyclic_edges;
    EmCycleDisposeFn on_dispose;
    void *user;
} EmCycleNode;

typedef struct EmSnapNode {
    uint64_t node_id;
    uint64_t mut_epoch;
    size_t rc;
    size_t borrows;
    uint32_t edge_begin;
    uint32_t edge_count;
} EmSnapNode;

typedef struct EmCycleSnapshot {
    EmSnapNode *nodes;
    uint32_t nodes_len, nodes_cap;
    uint32_t *edges;
    uint32_t edges_len, edges_cap;
    /* Only touched by the mutator (optional fast lookup in sync mode). */
    EmCycleNode **sync_ptrs;
    uint32_t sync_ptrs_cap;
} EmCycleSnapshot;

typedef struct EmCycleHints {
    /* Trial-deletion scratch buffers (reused across scans). */
    size_t *trial_rc;
    uint8_t *color;
    uint32_t *queue;
    uint32_t *uf_parent;
    uint32_t *uf_rank;
    uint32_t *comp_id;
    uint32_t *comp_count;
    uint32_t *comp_cursor;
    uint32_t scratch_cap;
    /* Output: white weakly-connected components indexed into snapshot.nodes. */
    uint32_t *comp_nodes;
    uint32_t comp_nodes_len, comp_nodes_cap;
    uint32_t *comp_offsets; /* length = comp_len + 1 when comp_len > 0; unreferenced (may be NULL) when comp_len == 0 */
    uint32_t comp_len, comp_offsets_cap;
    uint64_t last_scan_ns;
} EmCycleHints;

typedef struct EmCycleStats {
    uint64_t sync_runs;
    uint64_t async_submitted;
    uint64_t hints_committed;
    uint64_t hints_rejected_mutated;
    uint64_t nodes_collected;
    uint64_t nodes_rebuffered;
    uint64_t last_snapshot_ns;
    uint64_t last_scan_ns;
    uint64_t last_commit_ns;
} EmCycleStats;

typedef struct EmCycleGC {
    /* Mutator-only state (zero atomics). */
    uint64_t next_id;
    uint32_t next_gen;

    /* Open-addressing hash table: node_id -> EmCycleNode* (backward-shift delete). */
    uint64_t *ht_keys;
    EmCycleNode **ht_vals;
    size_t ht_cap;
    size_t live_len;

    /* Purple candidate buffer (O(1) push / swap-pop removal). */
    EmCycleNode **purple;
    uint32_t purple_len, purple_cap;

    /* Reusable BFS queue and teardown buffers on mutator thread. */
    EmCycleNode **work_queue;
    uint32_t work_cap;
    EmCycleNode **teardown_nodes;
    uint32_t teardown_cap;
    EmCycleNode **ext_cyc;
    uint32_t ext_cyc_cap;
    struct Hdr **ext_acyc;
    uint32_t ext_acyc_cap;

    /* Reusable sync-mode snapshot and hints. */
    EmCycleSnapshot sync_snap;
    EmCycleHints sync_hints;

    /* Background worker handoff state. */
    EmCycleSnapshot job_snap;
    EmCycleHints job_hints;
    pthread_t worker;
    pthread_mutex_t mu;
    pthread_cond_t cv;
    bool mutex_init;
    bool worker_started;
    bool worker_stop;
    bool job_pending;
    bool job_in_flight;
    bool in_dispose;
    atomic_int job_ready;

    EmCycleStats stats;
} EmCycleGC;

/* ---- Internal helpers (not part of the public API) ---- */

typedef struct EmCycDisposeFrame {
    const EmCycleGC *gc;
    struct EmCycDisposeFrame *prev;
} EmCycDisposeFrame;

#if defined(EMELA_CYCLE_GC_MULTI_TU)
EmCycDisposeFrame **em_cyc_dispose_head_slot(void);
#if defined(EMELA_CYCLE_GC_IMPLEMENTATION)
EmCycDisposeFrame **em_cyc_dispose_head_slot(void) {
    static _Thread_local EmCycDisposeFrame *head = NULL;
    return &head;
}
#endif
#elif defined(__GNUC__) || defined(__clang__)
EmCycDisposeFrame **em_cyc_dispose_head_slot(void);
__attribute__((weak, visibility("default")))
EmCycDisposeFrame **em_cyc_dispose_head_slot(void) {
    static _Thread_local EmCycDisposeFrame *head = NULL;
    return &head;
}
#else
static inline EmCycDisposeFrame **em_cyc_dispose_head_slot(void) {
    static _Thread_local EmCycDisposeFrame *head = NULL;
    return &head;
}
#endif

static inline bool em_cyc_is_disposing(const EmCycleGC *gc) {
    for (const EmCycDisposeFrame *f = *em_cyc_dispose_head_slot(); f; f = f->prev) {
        if (f->gc == gc) return true;
    }
    return false;
}

static inline void em_cyc_check_no_reentry(const EmCycleGC *gc) {
    if (!gc || gc->in_dispose) abort();
}

static inline void em_cyc_bump_epoch(uint64_t *epoch) {
    if (*epoch == UINT64_MAX) abort();
    ++(*epoch);
}

static inline uint32_t em_cyc_checked_add_u32(uint32_t a, uint32_t b) {
    if (b > UINT32_MAX - a) abort();
    return a + b;
}

static inline uint64_t em_cyc_now_ns(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) abort();
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

static inline uint64_t em_cyc_hash(uint64_t x) {
    x += 0x9e3779b97f4a7c15ull;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ull;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebull;
    return x ^ (x >> 31);
}

static inline void *em_cyc_xcalloc(size_t n, size_t sz) {
    void *p = calloc(n ? n : 1, sz ? sz : 1);
    if (!p) abort();
    return p;
}

static inline void *em_cyc_xrealloc(void *ptr, size_t n, size_t sz) {
    if (sz && n > SIZE_MAX / sz) abort();
    size_t bytes = n * sz;
    void *p = realloc(ptr, bytes ? bytes : 1);
    if (!p) abort();
    return p;
}

static inline uint32_t em_cyc_next_visit_gen(EmCycleGC *gc) {
    if (++gc->next_gen == 0) {
        /* Rare wraparound after ~4B scans: reset visit_gen across live nodes. */
        for (size_t i = 0; i < gc->ht_cap; ++i) {
            if (gc->ht_keys[i]) gc->ht_vals[i]->visit_gen = 0;
        }
        gc->next_gen = 1;
    }
    return gc->next_gen;
}

/* ---- O(1) live node table (backward-shift deletion, zero tombstones) ---- */

static inline void em_cyc_ht_grow(EmCycleGC *gc, size_t new_cap) {
    uint64_t *old_keys = gc->ht_keys;
    EmCycleNode **old_vals = gc->ht_vals;
    size_t old_cap = gc->ht_cap;

    gc->ht_keys = (uint64_t *)em_cyc_xcalloc(new_cap, sizeof(uint64_t));
    gc->ht_vals = (EmCycleNode **)em_cyc_xcalloc(new_cap, sizeof(EmCycleNode *));
    gc->ht_cap = new_cap;
    size_t mask = new_cap - 1;
    for (size_t i = 0; i < old_cap; ++i) {
        uint64_t k = old_keys[i];
        if (!k) continue;
        size_t pos = (size_t)em_cyc_hash(k) & mask;
        while (gc->ht_keys[pos]) pos = (pos + 1) & mask;
        gc->ht_keys[pos] = k;
        gc->ht_vals[pos] = old_vals[i];
    }
    free(old_keys);
    free(old_vals);
}

static inline void em_cyc_ht_insert(EmCycleGC *gc, uint64_t id, EmCycleNode *node) {
    if (!id || !node) abort();
    if (gc->ht_cap == 0) {
        em_cyc_ht_grow(gc, 64);
    } else if ((gc->live_len + 1) * 10 > gc->ht_cap * 6) {
        if (gc->ht_cap > SIZE_MAX / 2) abort();
        em_cyc_ht_grow(gc, gc->ht_cap * 2);
    }
    size_t mask = gc->ht_cap - 1;
    size_t pos = (size_t)em_cyc_hash(id) & mask;
    while (gc->ht_keys[pos]) {
        if (gc->ht_keys[pos] == id) abort();
        pos = (pos + 1) & mask;
    }
    gc->ht_keys[pos] = id;
    gc->ht_vals[pos] = node;
    ++gc->live_len;
}

static inline EmCycleNode *em_cyc_ht_lookup(const EmCycleGC *gc, uint64_t id) {
    if (!id || gc->ht_cap == 0) return NULL;
    size_t mask = gc->ht_cap - 1;
    size_t pos = (size_t)em_cyc_hash(id) & mask;
    for (;;) {
        uint64_t k = gc->ht_keys[pos];
        if (!k) return NULL;
        if (k == id) return gc->ht_vals[pos];
        pos = (pos + 1) & mask;
    }
}

static inline void em_cyc_ht_remove(EmCycleGC *gc, uint64_t id) {
    if (!id || gc->ht_cap == 0) abort();
    size_t mask = gc->ht_cap - 1;
    size_t pos = (size_t)em_cyc_hash(id) & mask;
    for (;;) {
        uint64_t k = gc->ht_keys[pos];
        if (!k) abort();
        if (k == id) break;
        pos = (pos + 1) & mask;
    }
    size_t hole = pos;
    size_t scan = (hole + 1) & mask;
    while (gc->ht_keys[scan]) {
        uint64_t k = gc->ht_keys[scan];
        size_t home = (size_t)em_cyc_hash(k) & mask;
        /* Shift k into hole iff hole lies cyclically in [home, scan). */
        size_t dist_scan = (scan - home) & mask;
        size_t dist_hole = (hole - home) & mask;
        if (dist_hole < dist_scan) {
            gc->ht_keys[hole] = k;
            gc->ht_vals[hole] = gc->ht_vals[scan];
            hole = scan;
        }
        scan = (scan + 1) & mask;
    }
    gc->ht_keys[hole] = 0;
    gc->ht_vals[hole] = NULL;
    --gc->live_len;
}

/* ---- Purple candidate buffer (internal helpers) ---- */

static inline bool em_cyc_purple_push(EmCycleGC *gc, EmCycleNode *n) {
    em_cyc_check_no_reentry(gc);
    if (!n) return false;
    if (n->owner != gc || n->dying) abort();
    if (n->h.rc == 0) return false;
    if (n->purple_index != UINT32_MAX) return false;
    if (gc->purple_len == gc->purple_cap) {
        uint32_t next_cap = gc->purple_cap ? gc->purple_cap * 2u : 64u;
        if (next_cap <= gc->purple_cap) abort();
        gc->purple = (EmCycleNode **)em_cyc_xrealloc(gc->purple, next_cap, sizeof(EmCycleNode *));
        gc->purple_cap = next_cap;
    }
    n->purple_index = gc->purple_len;
    gc->purple[gc->purple_len++] = n;
    return true;
}

static inline void em_cyc_purple_remove(EmCycleGC *gc, EmCycleNode *n) {
    em_cyc_check_no_reentry(gc);
    if (!n) return;
    if (n->owner != gc) abort();
    uint32_t idx = n->purple_index;
    if (idx == UINT32_MAX) return;
    if (idx >= gc->purple_len || gc->purple[idx] != n) abort();
    uint32_t last = --gc->purple_len;
    if (idx != last) {
        EmCycleNode *moved = gc->purple[last];
        gc->purple[idx] = moved;
        moved->purple_index = idx;
    }
    n->purple_index = UINT32_MAX;
}

/* ---- Snapshot extraction (mutator only, zero hashes) ---- */

static inline void em_cyc_snap_free(EmCycleSnapshot *s) {
    free(s->nodes);
    free(s->edges);
    free(s->sync_ptrs);
    memset(s, 0, sizeof *s);
}

static inline void em_cyc_hints_free(EmCycleHints *h) {
    free(h->trial_rc);
    free(h->color);
    free(h->queue);
    free(h->uf_parent);
    free(h->uf_rank);
    free(h->comp_id);
    free(h->comp_count);
    free(h->comp_cursor);
    free(h->comp_nodes);
    free(h->comp_offsets);
    memset(h, 0, sizeof *h);
}

static inline uint32_t em_cyc_snap_add_node(EmCycleGC *gc, EmCycleSnapshot *snap,
                                            EmCycleNode *u, uint32_t gen, bool save_ptr) {
    if (snap->nodes_len == snap->nodes_cap) {
        uint32_t next_cap = snap->nodes_cap ? snap->nodes_cap * 2u : 128u;
        if (next_cap <= snap->nodes_cap) abort();
        snap->nodes = (EmSnapNode *)em_cyc_xrealloc(snap->nodes, next_cap, sizeof(EmSnapNode));
        snap->nodes_cap = next_cap;
    }
    if (save_ptr && snap->nodes_len == snap->sync_ptrs_cap) {
        uint32_t next_cap = snap->sync_ptrs_cap ? snap->sync_ptrs_cap * 2u : 128u;
        if (next_cap <= snap->sync_ptrs_cap) abort();
        snap->sync_ptrs = (EmCycleNode **)em_cyc_xrealloc(
            snap->sync_ptrs, next_cap, sizeof(EmCycleNode *));
        snap->sync_ptrs_cap = next_cap;
    }
    if (snap->nodes_len == gc->work_cap) {
        uint32_t next_cap = gc->work_cap ? gc->work_cap * 2u : 128u;
        if (next_cap <= gc->work_cap) abort();
        gc->work_queue = (EmCycleNode **)em_cyc_xrealloc(
            gc->work_queue, next_cap, sizeof(EmCycleNode *));
        gc->work_cap = next_cap;
    }
    uint32_t idx = snap->nodes_len++;
    u->visit_gen = gen;
    u->snap_idx = idx;
    snap->nodes[idx] = (EmSnapNode){
        .node_id = u->node_id,
        .mut_epoch = u->mut_epoch,
        .rc = u->h.rc,
        .borrows = u->h.borrows,
        .edge_begin = 0,
        .edge_count = 0,
    };
    if (save_ptr) snap->sync_ptrs[idx] = u;
    gc->work_queue[idx] = u;
    return idx;
}

static inline void em_cyc_extract_snapshot(EmCycleGC *gc, EmCycleSnapshot *snap, bool save_ptr) {
    uint64_t t0 = em_cyc_now_ns();
    snap->nodes_len = 0;
    snap->edges_len = 0;
    uint32_t gen = em_cyc_next_visit_gen(gc);

    /* Seed BFS with all buffered purple roots, clearing the purple buffer. */
    for (uint32_t i = 0; i < gc->purple_len; ++i) {
        EmCycleNode *root = gc->purple[i];
        root->purple_index = UINT32_MAX;
        if (root->h.rc > 0 && root->visit_gen != gen) {
            (void)em_cyc_snap_add_node(gc, snap, root, gen, save_ptr);
        }
    }
    gc->purple_len = 0;

    /* Close subgraph under outgoing cyclic edges in O(|S| + |E(S)|). */
    for (uint32_t q = 0; q < snap->nodes_len; ++q) {
        EmCycleNode *u = gc->work_queue[q];
        uint32_t begin = snap->edges_len;
        uint32_t added = 0;
        for (uint32_t j = 0; j < u->n_cyclic; ++j) {
            EmCycleNode *v = u->cyclic_edges[j];
            if (!v) continue;
            if (v->visit_gen != gen) {
                (void)em_cyc_snap_add_node(gc, snap, v, gen, save_ptr);
            }
            if (snap->edges_len == snap->edges_cap) {
                uint32_t next_cap = snap->edges_cap ? snap->edges_cap * 2u : 256u;
                if (next_cap <= snap->edges_cap) abort();
                snap->edges = (uint32_t *)em_cyc_xrealloc(
                    snap->edges, next_cap, sizeof(uint32_t));
                snap->edges_cap = next_cap;
            }
            snap->edges[snap->edges_len++] = v->snap_idx;
            ++added;
        }
        snap->nodes[q].edge_begin = begin;
        snap->nodes[q].edge_count = added;
    }
    gc->stats.last_snapshot_ns = em_cyc_now_ns() - t0;
}

/* ---- Shared pure flat trial-deletion + WCC partitioning ---- */

static inline uint32_t em_cyc_uf_find(uint32_t *parent, uint32_t x) {
    uint32_t r = x;
    while (parent[r] != r) r = parent[r];
    while (parent[x] != r) {
        uint32_t next = parent[x];
        parent[x] = r;
        x = next;
    }
    return r;
}

static inline void em_cyc_uf_union(uint32_t *parent, uint32_t *rank, uint32_t a, uint32_t b) {
    a = em_cyc_uf_find(parent, a);
    b = em_cyc_uf_find(parent, b);
    if (a == b) return;
    if (rank[a] < rank[b]) {
        parent[a] = b;
    } else if (rank[a] > rank[b]) {
        parent[b] = a;
    } else {
        parent[b] = a;
        ++rank[a];
    }
}

static inline void em_cyc_hints_reserve(EmCycleHints *h, uint32_t n) {
    if (n <= h->scratch_cap) return;
    uint32_t next_cap = h->scratch_cap ? h->scratch_cap : 128u;
    while (next_cap < n) {
        if (next_cap > UINT32_MAX / 2u) abort();
        next_cap *= 2u;
    }
    h->trial_rc = (size_t *)em_cyc_xrealloc(h->trial_rc, next_cap, sizeof(size_t));
    h->color = (uint8_t *)em_cyc_xrealloc(h->color, next_cap, sizeof(uint8_t));
    h->queue = (uint32_t *)em_cyc_xrealloc(h->queue, next_cap, sizeof(uint32_t));
    h->uf_parent = (uint32_t *)em_cyc_xrealloc(h->uf_parent, next_cap, sizeof(uint32_t));
    h->uf_rank = (uint32_t *)em_cyc_xrealloc(h->uf_rank, next_cap, sizeof(uint32_t));
    h->comp_id = (uint32_t *)em_cyc_xrealloc(h->comp_id, next_cap, sizeof(uint32_t));
    h->comp_count = (uint32_t *)em_cyc_xrealloc(h->comp_count, next_cap, sizeof(uint32_t));
    h->comp_cursor = (uint32_t *)em_cyc_xrealloc(h->comp_cursor, next_cap, sizeof(uint32_t));
    h->scratch_cap = next_cap;
}

static inline void em_cyc_analyze_snapshot(const EmCycleSnapshot *snap, EmCycleHints *h) {
    if (!snap || !h) abort();
    uint64_t t0 = em_cyc_now_ns();
    uint32_t n = snap->nodes_len;
    h->comp_nodes_len = 0;
    h->comp_len = 0;
    if (n == 0) {
        if (snap->edges_len != 0) abort();
        h->last_scan_ns = em_cyc_now_ns() - t0;
        return;
    }
    em_cyc_hints_reserve(h, n);

    /* 1. Validate canonical CSR layout, initialize trial RC and colors (0 = WHITE, 1 = BLACK). */
    uint32_t expected_off = 0;
    for (uint32_t i = 0; i < n; ++i) {
        if (snap->nodes[i].rc == 0) abort();
        if (snap->nodes[i].edge_begin != expected_off) abort();
        if (snap->nodes[i].edge_count > snap->edges_len - expected_off) abort();
        expected_off += snap->nodes[i].edge_count;
        h->trial_rc[i] = snap->nodes[i].rc;
        h->color[i] = 0;
    }
    if (expected_off != snap->edges_len) abort();
    /* 2. Subtract all edges internal to snapshot S (rejecting invalid dst or in_degree > rc). */
    for (uint32_t e = 0; e < snap->edges_len; ++e) {
        uint32_t dst = snap->edges[e];
        if (dst >= n) abort();
        if (h->trial_rc[dst] == 0) abort();
        --h->trial_rc[dst];
    }
    /* 3. Seed BLACK BFS with nodes retaining external refs or active borrows. */
    uint32_t q_len = 0;
    for (uint32_t i = 0; i < n; ++i) {
        if (h->trial_rc[i] > 0 || snap->nodes[i].borrows > 0) {
            h->color[i] = 1;
            h->queue[q_len++] = i;
        }
    }
    /* 4. Transitively mark everything reachable from live/borrowed roots BLACK. */
    for (uint32_t q = 0; q < q_len; ++q) {
        uint32_t u = h->queue[q];
        uint32_t begin = snap->nodes[u].edge_begin;
        uint32_t end = begin + snap->nodes[u].edge_count;
        for (uint32_t e = begin; e < end; ++e) {
            uint32_t v = snap->edges[e];
            if (!h->color[v]) {
                h->color[v] = 1;
                h->queue[q_len++] = v;
            }
        }
    }
    /* 5. Partition WHITE nodes into weakly-connected components via union-find. */
    uint32_t white_count = 0;
    for (uint32_t i = 0; i < n; ++i) {
        h->uf_parent[i] = i;
        h->uf_rank[i] = 0;
        h->comp_id[i] = UINT32_MAX;
        if (!h->color[i]) ++white_count;
    }
    if (white_count == 0) {
        h->last_scan_ns = em_cyc_now_ns() - t0;
        return;
    }
    for (uint32_t u = 0; u < n; ++u) {
        if (h->color[u]) continue;
        uint32_t begin = snap->nodes[u].edge_begin;
        uint32_t end = begin + snap->nodes[u].edge_count;
        for (uint32_t e = begin; e < end; ++e) {
            uint32_t v = snap->edges[e];
            if (!h->color[v]) em_cyc_uf_union(h->uf_parent, h->uf_rank, u, v);
        }
    }
    /* 6. Assign dense component IDs and count sizes. */
    uint32_t comps = 0;
    for (uint32_t i = 0; i < n; ++i) {
        if (h->color[i]) continue;
        uint32_t r = em_cyc_uf_find(h->uf_parent, i);
        if (h->comp_id[r] == UINT32_MAX) {
            h->comp_id[r] = comps;
            h->comp_count[comps] = 0;
            ++comps;
        }
        uint32_t cid = h->comp_id[r];
        h->comp_id[i] = cid;
        ++h->comp_count[cid];
    }
    if (comps + 1u > h->comp_offsets_cap) {
        uint32_t next_cap = h->comp_offsets_cap ? h->comp_offsets_cap : 32u;
        while (next_cap < comps + 1u) {
            if (next_cap > UINT32_MAX / 2u) abort();
            next_cap *= 2u;
        }
        h->comp_offsets = (uint32_t *)em_cyc_xrealloc(
            h->comp_offsets, next_cap, sizeof(uint32_t));
        h->comp_offsets_cap = next_cap;
    }
    if (white_count > h->comp_nodes_cap) {
        uint32_t next_cap = h->comp_nodes_cap ? h->comp_nodes_cap : 128u;
        while (next_cap < white_count) {
            if (next_cap > UINT32_MAX / 2u) abort();
            next_cap *= 2u;
        }
        h->comp_nodes = (uint32_t *)em_cyc_xrealloc(
            h->comp_nodes, next_cap, sizeof(uint32_t));
        h->comp_nodes_cap = next_cap;
    }
    uint32_t off = 0;
    for (uint32_t c = 0; c < comps; ++c) {
        h->comp_offsets[c] = off;
        h->comp_cursor[c] = off;
        off += h->comp_count[c];
    }
    h->comp_offsets[comps] = off;
    for (uint32_t i = 0; i < n; ++i) {
        if (h->color[i]) continue;
        uint32_t cid = h->comp_id[i];
        h->comp_nodes[h->comp_cursor[cid]++] = i;
    }
    h->comp_nodes_len = white_count;
    h->comp_len = comps;
    h->last_scan_ns = em_cyc_now_ns() - t0;
}

/* ---- Mutator node operations (zero atomics) ---- */

static inline void em_cyc_release(EmCycleGC *gc, EmCycleNode *n);

static inline void em_cyc_free_raw_node(EmCycleNode *n) {
    free(n->cyclic_edges);
    free(n->acyclic_edges);
    n->owner = NULL;
#if defined(EMELA_LEAK_CHECK) && EMELA_LEAK_CHECK
    if (!em_live) abort();
    --em_live;
#endif
    free(n);
}

/* ---- Public API: allocation, RC, edge, and borrow operations ---- */

static inline EmCycleNode *em_cyc_alloc(EmCycleGC *gc, uint32_t n_cyclic, uint32_t n_acyclic,
                                        EmCycleDisposeFn on_dispose, void *user) {
    em_cyc_check_no_reentry(gc);
    if (gc->next_id == UINT64_MAX) abort();
    ++gc->next_id;
    EmCycleNode *n = (EmCycleNode *)em_alloc(sizeof *n);
    n->h = (struct Hdr){1, 0, 0, CYCLIC, NULL};
    n->owner = gc;
    n->node_id = gc->next_id;
    n->mut_epoch = 0;
    n->purple_index = UINT32_MAX;
    n->visit_gen = 0;
    n->snap_idx = 0;
    n->n_cyclic = n_cyclic;
    n->n_acyclic = n_acyclic;
    n->dying = false;
    n->cyclic_edges = n_cyclic ? (EmCycleNode **)em_cyc_xcalloc(n_cyclic, sizeof(EmCycleNode *)) : NULL;
    n->acyclic_edges = n_acyclic ? (struct Hdr **)em_cyc_xcalloc(n_acyclic, sizeof(struct Hdr *)) : NULL;
    n->on_dispose = on_dispose;
    n->user = user;
    em_cyc_ht_insert(gc, n->node_id, n);
    return n;
}

typedef struct EmCycleTypeDesc {
    uint32_t type_id;
    uint32_t n_cyclic;
    uint32_t n_acyclic;
} EmCycleTypeDesc;

static inline EmCycleNode *em_cyc_alloc_typed(EmCycleGC *gc, const EmCycleTypeDesc *desc,
                                              EmCycleDisposeFn on_dispose, void *user) {
    em_cyc_check_no_reentry(gc);
    if (!desc) abort();
    return em_cyc_alloc(gc, desc->n_cyclic, desc->n_acyclic, on_dispose, user);
}

static inline EmCycleNode *em_cyc_retain(EmCycleGC *gc, EmCycleNode *n) {
    em_cyc_check_no_reentry(gc);
    if (!n) return NULL;
    if (n->owner != gc || n->dying || n->h.shape != CYCLIC || n->h.rc == 0 || n->h.rc == SIZE_MAX) abort();
    ++n->h.rc;
    em_cyc_bump_epoch(&n->mut_epoch);
    return n;
}

/* Internal helper. */
static inline void em_cyc_push_work(EmCycleGC *gc, EmCycleNode *n, uint32_t *len) {
    if (*len == gc->work_cap) {
        uint32_t next_cap = gc->work_cap ? gc->work_cap * 2u : 128u;
        if (next_cap <= gc->work_cap) abort();
        gc->work_queue = (EmCycleNode **)em_cyc_xrealloc(
            gc->work_queue, next_cap, sizeof(EmCycleNode *));
        gc->work_cap = next_cap;
    }
    gc->work_queue[(*len)++] = n;
}

/* Iterative zero-RC cascade + purple buffering on non-zero decrements. */
static inline void em_cyc_release(EmCycleGC *gc, EmCycleNode *n) {
    em_cyc_check_no_reentry(gc);
    if (!n) return;
    if (n->owner != gc || n->h.shape != CYCLIC || n->h.rc == 0) abort();
    if (--n->h.rc > 0) {
        em_cyc_bump_epoch(&n->mut_epoch);
        (void)em_cyc_purple_push(gc, n);
        return;
    }
    if (n->h.borrows) abort();
    uint32_t top = 0;
    em_cyc_push_work(gc, n, &top);
    while (top > 0) {
        EmCycleNode *x = gc->work_queue[--top];
        x->dying = true;
        em_cyc_purple_remove(gc, x);
        em_cyc_ht_remove(gc, x->node_id);
        if (x->on_dispose) {
            EmCycDisposeFrame **slot = em_cyc_dispose_head_slot();
            EmCycDisposeFrame frame = { gc, *slot };
            *slot = &frame;
            gc->in_dispose = true;
            x->on_dispose(x, x->user);
            gc->in_dispose = false;
            *slot = frame.prev;
        }
        for (uint32_t j = 0; j < x->n_acyclic; ++j) {
            struct Hdr *hdr = x->acyclic_edges[j];
            x->acyclic_edges[j] = NULL;
            if (hdr) em_drop(hdr);
        }
        for (uint32_t j = 0; j < x->n_cyclic; ++j) {
            EmCycleNode *child = x->cyclic_edges[j];
            x->cyclic_edges[j] = NULL;
            if (!child) continue;
            if (child->owner != gc || child->h.shape != CYCLIC || child->h.rc == 0) abort();
            if (--child->h.rc == 0) {
                if (child->h.borrows) abort();
                em_cyc_push_work(gc, child, &top);
            } else {
                em_cyc_bump_epoch(&child->mut_epoch);
                (void)em_cyc_purple_push(gc, child);
            }
        }
        em_cyc_free_raw_node(x);
    }
}

static inline void em_cyc_set_edge(EmCycleGC *gc, EmCycleNode *parent,
                                   uint32_t idx, EmCycleNode *child) {
    em_cyc_check_no_reentry(gc);
    if (!parent || parent->owner != gc || parent->dying || parent->h.shape != CYCLIC || parent->h.rc == 0) abort();
    if (idx >= parent->n_cyclic) abort();
    if (child && (child->owner != gc || child->dying)) abort();
    if (child) em_cyc_retain(gc, child);
    EmCycleNode *old = parent->cyclic_edges[idx];
    parent->cyclic_edges[idx] = child;
    em_cyc_bump_epoch(&parent->mut_epoch);
    if (old) em_cyc_release(gc, old);
}

static inline void em_cyc_set_acyclic(EmCycleGC *gc, EmCycleNode *parent,
                                      uint32_t idx, struct Hdr *hdr) {
    em_cyc_check_no_reentry(gc);
    if (!parent || parent->owner != gc || parent->dying || parent->h.shape != CYCLIC || parent->h.rc == 0) abort();
    if (idx >= parent->n_acyclic) abort();
    if (hdr && hdr->shape == CYCLIC) abort();
    if (hdr) em_dup(hdr);
    struct Hdr *old = parent->acyclic_edges[idx];
    parent->acyclic_edges[idx] = hdr;
    em_cyc_bump_epoch(&parent->mut_epoch);
    if (old) em_drop(old);
}

static inline void em_cyc_borrow_begin(EmCycleNode *n) {
    if (!n || !n->owner || n->owner->in_dispose || n->dying || n->h.shape != CYCLIC ||
        n->h.rc == 0 || n->h.borrows == SIZE_MAX) abort();
    ++n->h.borrows;
    em_cyc_bump_epoch(&n->mut_epoch);
}

static inline void em_cyc_borrow_end(EmCycleGC *gc, EmCycleNode *n) {
    em_cyc_check_no_reentry(gc);
    if (!n || n->owner != gc || n->dying || n->h.shape != CYCLIC || n->h.rc == 0 || n->h.borrows == 0) abort();
    --n->h.borrows;
    em_cyc_bump_epoch(&n->mut_epoch);
    if (n->h.borrows == 0) (void)em_cyc_purple_push(gc, n);
}

/* ---- Two-phase safe teardown of a validated dead cyclic component ---- */

static inline void em_cyc_ensure_teardown(EmCycleGC *gc, uint32_t n_nodes,
                                          uint32_t n_ext_cyc, uint32_t n_ext_acyc) {
    if (n_nodes > gc->teardown_cap) {
        uint32_t next_cap = gc->teardown_cap ? gc->teardown_cap : 128u;
        while (next_cap < n_nodes) {
            if (next_cap > UINT32_MAX / 2u) abort();
            next_cap *= 2u;
        }
        gc->teardown_nodes = (EmCycleNode **)em_cyc_xrealloc(
            gc->teardown_nodes, next_cap, sizeof(EmCycleNode *));
        gc->teardown_cap = next_cap;
    }
    if (n_ext_cyc > gc->ext_cyc_cap) {
        uint32_t next_cap = gc->ext_cyc_cap ? gc->ext_cyc_cap : 128u;
        while (next_cap < n_ext_cyc) {
            if (next_cap > UINT32_MAX / 2u) abort();
            next_cap *= 2u;
        }
        gc->ext_cyc = (EmCycleNode **)em_cyc_xrealloc(
            gc->ext_cyc, next_cap, sizeof(EmCycleNode *));
        gc->ext_cyc_cap = next_cap;
    }
    if (n_ext_acyc > gc->ext_acyc_cap) {
        uint32_t next_cap = gc->ext_acyc_cap ? gc->ext_acyc_cap : 128u;
        while (next_cap < n_ext_acyc) {
            if (next_cap > UINT32_MAX / 2u) abort();
            next_cap *= 2u;
        }
        gc->ext_acyc = (struct Hdr **)em_cyc_xrealloc(
            gc->ext_acyc, next_cap, sizeof(struct Hdr *));
        gc->ext_acyc_cap = next_cap;
    }
}

static inline size_t em_cyc_free_component(EmCycleGC *gc, uint32_t len) {
    uint32_t need_cyc = 0;
    uint32_t need_acyc = 0;
    /* Pre-count only non-NULL outgoing edges with checked uint32_t arithmetic before unlinking. */
    for (uint32_t i = 0; i < len; ++i) {
        EmCycleNode *u = gc->teardown_nodes[i];
        for (uint32_t j = 0; j < u->n_acyclic; ++j) {
            if (u->acyclic_edges[j]) need_acyc = em_cyc_checked_add_u32(need_acyc, 1u);
        }
        for (uint32_t j = 0; j < u->n_cyclic; ++j) {
            if (u->cyclic_edges[j]) need_cyc = em_cyc_checked_add_u32(need_cyc, 1u);
        }
    }
    em_cyc_ensure_teardown(gc, len, need_cyc, need_acyc);

    uint32_t dead_gen = em_cyc_next_visit_gen(gc);
    /* (a) Mark component dead, unlink from purple & live table first. */
    for (uint32_t i = 0; i < len; ++i) {
        EmCycleNode *u = gc->teardown_nodes[i];
        u->dying = true;
        u->visit_gen = dead_gen;
        em_cyc_purple_remove(gc, u);
        em_cyc_ht_remove(gc, u->node_id);
    }

    /* (b) Run dispose hooks and detach outgoing edges before freeing nodes. */
    uint32_t ext_cyc_len = 0;
    uint32_t ext_acyc_len = 0;
    for (uint32_t i = 0; i < len; ++i) {
        EmCycleNode *u = gc->teardown_nodes[i];
        if (u->on_dispose) {
            EmCycDisposeFrame **slot = em_cyc_dispose_head_slot();
            EmCycDisposeFrame frame = { gc, *slot };
            *slot = &frame;
            gc->in_dispose = true;
            u->on_dispose(u, u->user);
            gc->in_dispose = false;
            *slot = frame.prev;
        }
        for (uint32_t j = 0; j < u->n_acyclic; ++j) {
            struct Hdr *hdr = u->acyclic_edges[j];
            u->acyclic_edges[j] = NULL;
            if (hdr) {
                if (ext_acyc_len >= gc->ext_acyc_cap) abort();
                gc->ext_acyc[ext_acyc_len++] = hdr;
            }
        }
        for (uint32_t j = 0; j < u->n_cyclic; ++j) {
            EmCycleNode *v = u->cyclic_edges[j];
            u->cyclic_edges[j] = NULL;
            if (v && v->visit_gen != dead_gen) {
                if (ext_cyc_len >= gc->ext_cyc_cap) abort();
                gc->ext_cyc[ext_cyc_len++] = v;
            }
        }
    }
    /* (c) Free every node in the dead component. */
    for (uint32_t i = 0; i < len; ++i) {
        em_cyc_free_raw_node(gc->teardown_nodes[i]);
    }
    /* (d) Drop external acyclic targets and release external cyclic targets. */
    for (uint32_t i = 0; i < ext_acyc_len; ++i) {
        em_drop(gc->ext_acyc[i]);
    }
    for (uint32_t i = 0; i < ext_cyc_len; ++i) {
        em_cyc_release(gc, gc->ext_cyc[i]);
    }
    gc->stats.nodes_collected += len;
    return len;
}

/* ---- Synchronous collection ---- */

static inline size_t em_cyc_collect_sync(EmCycleGC *gc) {
    em_cyc_check_no_reentry(gc);
    if (gc->purple_len == 0) return 0;
    ++gc->stats.sync_runs;
    em_cyc_extract_snapshot(gc, &gc->sync_snap, true);
    em_cyc_analyze_snapshot(&gc->sync_snap, &gc->sync_hints);
    gc->stats.last_scan_ns = gc->sync_hints.last_scan_ns;
    if (gc->sync_hints.comp_nodes_len == 0) {
        gc->stats.last_commit_ns = 0;
        return 0;
    }
    uint64_t t0 = em_cyc_now_ns();
    uint32_t total = gc->sync_hints.comp_nodes_len;
    em_cyc_ensure_teardown(gc, total, 0, 0);
    for (uint32_t i = 0; i < total; ++i) {
        gc->teardown_nodes[i] = gc->sync_snap.sync_ptrs[gc->sync_hints.comp_nodes[i]];
    }
    size_t freed = em_cyc_free_component(gc, total);
    gc->stats.last_commit_ns = em_cyc_now_ns() - t0;
    return freed;
}

/* ---- Concurrent background worker + safepoint confirmation ---- */

static void *em_cyc_worker_main(void *arg) {
    EmCycleGC *gc = (EmCycleGC *)arg;
    for (;;) {
        pthread_mutex_lock(&gc->mu);
        while (!gc->job_pending && !gc->worker_stop) {
            pthread_cond_wait(&gc->cv, &gc->mu);
        }
        if (gc->worker_stop && !gc->job_pending) {
            pthread_mutex_unlock(&gc->mu);
            return NULL;
        }
        gc->job_pending = false;
        pthread_mutex_unlock(&gc->mu);

        /* Reads ONLY private job_snap; writes ONLY private job_hints. */
        em_cyc_analyze_snapshot(&gc->job_snap, &gc->job_hints);
        atomic_store_explicit(&gc->job_ready, 1, memory_order_release);
    }
}

/* ---- Public API: lifecycle and background worker control ---- */

static inline void em_cyc_gc_init(EmCycleGC *gc) {
    if (!gc || em_cyc_is_disposing(gc)) abort();
    memset(gc, 0, sizeof *gc);
    atomic_init(&gc->job_ready, 0);
}

static inline void em_cyc_start_worker(EmCycleGC *gc) {
    em_cyc_check_no_reentry(gc);
    if (gc->worker_started) return;
    if (!gc->mutex_init) {
        if (pthread_mutex_init(&gc->mu, NULL) != 0) abort();
        if (pthread_cond_init(&gc->cv, NULL) != 0) abort();
        gc->mutex_init = true;
    }
    gc->worker_stop = false;
    gc->job_pending = false;
    gc->job_in_flight = false;
    atomic_store_explicit(&gc->job_ready, 0, memory_order_relaxed);
    if (pthread_create(&gc->worker, NULL, em_cyc_worker_main, gc) != 0) abort();
    gc->worker_started = true;
}

static inline bool em_cyc_begin_async(EmCycleGC *gc) {
    em_cyc_check_no_reentry(gc);
    if (!gc->worker_started || gc->job_in_flight || gc->purple_len == 0) return false;
    em_cyc_extract_snapshot(gc, &gc->job_snap, false);
    if (gc->job_snap.nodes_len == 0) return false;
    gc->job_in_flight = true;
    ++gc->stats.async_submitted;
    pthread_mutex_lock(&gc->mu);
    gc->job_pending = true;
    pthread_cond_signal(&gc->cv);
    pthread_mutex_unlock(&gc->mu);
    return true;
}

static inline size_t em_cyc_poll_commit(EmCycleGC *gc) {
    em_cyc_check_no_reentry(gc);
    if (!gc->job_in_flight) return 0;
    if (!atomic_load_explicit(&gc->job_ready, memory_order_acquire)) return 0;

    uint64_t t0 = em_cyc_now_ns();
    gc->stats.last_scan_ns = gc->job_hints.last_scan_ns;
    size_t freed_total = 0;

    for (uint32_t c = 0; c < gc->job_hints.comp_len; ++c) {
        uint32_t begin = gc->job_hints.comp_offsets[c];
        uint32_t end = gc->job_hints.comp_offsets[c + 1u];
        uint32_t len = end - begin;
        em_cyc_ensure_teardown(gc, len, 0, 0);

        bool valid = true;
        for (uint32_t k = 0; k < len; ++k) {
            const EmSnapNode *sn = &gc->job_snap.nodes[gc->job_hints.comp_nodes[begin + k]];
            EmCycleNode *live = em_cyc_ht_lookup(gc, sn->node_id);
            if (!live || live->mut_epoch != sn->mut_epoch || live->h.rc != sn->rc ||
                live->h.borrows != 0) {
                valid = false;
                gc->teardown_nodes[k] = NULL;
            } else {
                gc->teardown_nodes[k] = live;
            }
        }
        if (valid) {
            ++gc->stats.hints_committed;
            freed_total += em_cyc_free_component(gc, len);
        } else {
            ++gc->stats.hints_rejected_mutated;
            /* Re-buffer all still-live nodes of the invalidated component. */
            for (uint32_t k = 0; k < len; ++k) {
                const EmSnapNode *sn = &gc->job_snap.nodes[gc->job_hints.comp_nodes[begin + k]];
                EmCycleNode *live = em_cyc_ht_lookup(gc, sn->node_id);
                if (live && live->h.rc > 0) {
                    if (em_cyc_purple_push(gc, live)) {
                        ++gc->stats.nodes_rebuffered;
                    }
                }
            }
        }
    }

    atomic_store_explicit(&gc->job_ready, 0, memory_order_relaxed);
    gc->job_in_flight = false;
    gc->stats.last_commit_ns = em_cyc_now_ns() - t0;
    return freed_total;
}

static inline size_t em_cyc_wait_and_commit(EmCycleGC *gc) {
    em_cyc_check_no_reentry(gc);
    if (!gc->job_in_flight) return 0;
    while (!atomic_load_explicit(&gc->job_ready, memory_order_acquire)) {
        struct timespec req = {0, 10000}; /* 10 us */
        nanosleep(&req, NULL);
    }
    return em_cyc_poll_commit(gc);
}

static inline void em_cyc_stop_worker(EmCycleGC *gc) {
    em_cyc_check_no_reentry(gc);
    if (!gc->worker_started) return;
    if (gc->job_in_flight) {
        (void)em_cyc_wait_and_commit(gc);
    }
    pthread_mutex_lock(&gc->mu);
    gc->worker_stop = true;
    pthread_cond_signal(&gc->cv);
    pthread_mutex_unlock(&gc->mu);
    if (pthread_join(gc->worker, NULL) != 0) abort();
    gc->worker_started = false;
}

static inline void em_cyc_gc_destroy(EmCycleGC *gc) {
    em_cyc_check_no_reentry(gc);
    em_cyc_stop_worker(gc);
    if (gc->purple_len > 0) {
        (void)em_cyc_collect_sync(gc);
    }
    if (gc->live_len != 0) abort();
    if (gc->mutex_init) {
        pthread_cond_destroy(&gc->cv);
        pthread_mutex_destroy(&gc->mu);
        gc->mutex_init = false;
    }
    free(gc->ht_keys);
    free(gc->ht_vals);
    free(gc->purple);
    free(gc->work_queue);
    free(gc->teardown_nodes);
    free(gc->ext_cyc);
    free(gc->ext_acyc);
    em_cyc_snap_free(&gc->sync_snap);
    em_cyc_hints_free(&gc->sync_hints);
    em_cyc_snap_free(&gc->job_snap);
    em_cyc_hints_free(&gc->job_hints);
    memset(gc, 0, sizeof *gc);
}

#endif
