#ifndef EMELA_CONC_RT_H
#define EMELA_CONC_RT_H
#include "emela_rt.h"
#include <stdatomic.h>
#include <pthread.h>
#include <stdio.h>
#if !defined(__GNUC__) || defined(__clang__)
#pragma STDC FP_CONTRACT OFF
#endif

static inline void ec_check(int error) { if (error) abort(); }
typedef void (*EmAction)(void *);
typedef enum { EmNormal, EmFail, EmInterrupt, EmDie, EmPipe } EmExit;
typedef struct { unsigned ids[10]; size_t count, overflow;  } EmStarvationWaiters;
static inline void em_waiter(EmStarvationWaiters *w, unsigned id) {
    if (w->count<10) w->ids[w->count++]=id;
    else ++w->overflow;
}
typedef struct { unsigned *ids; size_t count, capacity, overflow; } OrderedNotes;
typedef struct { EmExit kind; unsigned primary; OrderedNotes notes; } LaunchState;
static inline void em_notes_destroy(OrderedNotes *n) {
    if (n->ids) {
        free(n->ids);
#if defined(EMELA_LEAK_CHECK) && EMELA_LEAK_CHECK
        if (!atomic_fetch_sub(&em_live,1)) abort();
#endif
    }
    *n=(OrderedNotes){0};
}
static inline void em_note(OrderedNotes *n, unsigned id) {
    if (n->count==n->capacity) {
        if (n->capacity>SIZE_MAX/sizeof(unsigned)/2) abort();
        size_t cap=n->capacity ? 2*n->capacity : 4;
        unsigned *ids=n->ids ? realloc(n->ids,cap*sizeof *ids) : em_alloc(cap*sizeof *ids);
        if (!ids) abort();
        n->ids=ids;
        n->capacity=cap;
    }
    n->ids[n->count++]=id;
}
static inline LaunchState em_clone_state(LaunchState x) {
    LaunchState copy={.kind=x.kind,.primary=x.primary};
    for (size_t i=0;i<x.notes.count;++i) em_note(&copy.notes,x.notes.ids[i]);
    return copy;
}
static inline void em_append(OrderedNotes *n, LaunchState x) {
    Bool same=n->ids==x.notes.ids;
    em_note(n,x.primary);
    for (size_t i=0;i<x.notes.count;++i) em_note(n,same ? n->ids[i] : x.notes.ids[i]);
}
static inline void em_raise(LaunchState *s, LaunchState x) {
    if (x.kind>s->kind) {
        LaunchState copy=em_clone_state(x);
        em_notes_destroy(&s->notes);
        *s=copy;
    } else if (x.kind==EmDie && s->kind==EmDie) em_append(&s->notes,x);
}
static inline int em_status(LaunchState s) {
    const int status[]={0,1,130,101,141};
    return status[s.kind];
}
typedef struct { atomic_int used; EmAction body, drop; void *arg; } LinearCont;
static inline void em_resume(LinearCont *c) {
    if (atomic_exchange(&c->used,1)) abort();
    c->body(c->arg);
}
static inline void em_unwind(LinearCont *c) {
    int fresh=0;
    if (atomic_compare_exchange_strong(&c->used,&fresh,2)) c->drop(c->arg);
}

/* One monitor per tree. Child storage survives until the tree is joined. */
typedef struct { pthread_mutex_t lock; pthread_cond_t changed; } EmTree;
static inline void em_tree_init(EmTree *t) {
    ec_check(pthread_mutex_init(&t->lock,NULL));
    ec_check(pthread_cond_init(&t->changed,NULL));
}
static inline void em_tree_destroy(EmTree *t) {
    ec_check(pthread_cond_destroy(&t->changed));
    ec_check(pthread_mutex_destroy(&t->lock));
}
typedef struct EmGroup EmGroup;
typedef EmExit (*EmNotify)(void *, LaunchState, LaunchState *);
typedef struct EmChild {
    struct EmChild *next;
    EmGroup *nested,*group;
    atomic_bool canceled;
    Bool done, notifying;
} EmChild;
struct EmGroup {
    EmTree *tree;
    EmChild *first,*last,*parent;
    size_t active;
    Bool background, releasing, interrupted, external, closed, failed;
    LaunchState result;
    EmNotify notify;
    void *arg;
};
typedef EmGroup TasksGroup;
typedef EmGroup BackgroundGroup;
typedef enum { EmAncestor, EmSelfExhaustion, EmLaunchStop, EmUnrelated } EmTarget;
typedef enum { EmNone, EmScope, EmAll } EmMask;
static inline void em_forward_locked(EmGroup *g, Bool external) {
    if (external) g->external=1;
    g->interrupted=1;
    for (EmChild *c=g->first;c;c=c->next) if (!c->done) {
        atomic_store(&c->canceled,1);
        if (c->nested) em_forward_locked(c->nested,1);
    }
}
static inline void em_forward(EmGroup *g, EmTarget target, EmMask mask) {
    (void)mask;
    if (target==EmUnrelated) return;
    ec_check(pthread_mutex_lock(&g->tree->lock));
    em_forward_locked(g,1);
    ec_check(pthread_mutex_unlock(&g->tree->lock));
}
static inline Bool em_attach_locked(EmChild *c, EmGroup *nested) {
    if (c->group->tree!=nested->tree || c->done || c->notifying || c->nested ||
        nested->parent || nested->releasing) return 0;
    for (EmGroup *p=c->group;p;p=p->parent ? p->parent->group : NULL)
        if (p==nested) return 0;
    c->nested=nested;
    nested->parent=c;
    if (atomic_load(&c->canceled)) em_forward_locked(nested,1);
    return 1;
}
static inline Bool em_attach(EmChild *c, EmGroup *nested) {
    EmTree *t=c->group->tree;
    ec_check(pthread_mutex_lock(&t->lock));
    Bool ok=em_attach_locked(c,nested);
    ec_check(pthread_mutex_unlock(&t->lock));
    return ok;
}
static inline void em_detach_locked(EmGroup *nested) {
    if (nested->parent) {
        nested->parent->nested=NULL;
        nested->parent=NULL;
    }
}
static inline Bool em_detach(EmGroup *nested) {
    EmTree *t=nested->tree;
    ec_check(pthread_mutex_lock(&t->lock));
    Bool ok=nested->parent && !nested->active && !nested->releasing;
    if (ok) em_detach_locked(nested);
    ec_check(pthread_mutex_unlock(&t->lock));
    return ok;
}
static inline Bool em_start(EmGroup *g, EmChild *c, EmGroup *nested) {
    ec_check(pthread_mutex_lock(&g->tree->lock));
    Bool ok=!g->closed && !g->releasing;
    if (ok) {
        if (nested && nested->tree!=g->tree) abort();
        c->next=NULL; c->group=g; c->nested=NULL; c->done=c->notifying=0;
        atomic_init(&c->canceled,g->interrupted);
        if (nested && !em_attach_locked(c,nested)) abort();
        if (g->last) g->last->next=c;
        else g->first=c;
        g->last=c; ++g->active;
    } else if (g->failed) em_append(&g->result.notes,(LaunchState){.kind=EmDie});
    else em_raise(&g->result,(LaunchState){.kind=EmDie});
    ec_check(pthread_mutex_unlock(&g->tree->lock));
    return ok;
}
static inline void em_finish(EmGroup *g, EmChild *c, LaunchState x) {
    EmTree *t=g->tree;
    ec_check(pthread_mutex_lock(&t->lock));
    if (c->done || c->notifying || !g->active || c->nested) abort();
    Bool failure=x.kind==EmFail || x.kind==EmDie;
    if (failure && g->background && g->notify) {
        c->notifying=1;
        ec_check(pthread_mutex_unlock(&t->lock));
        LaunchState defect={0};
        EmExit out=g->notify(g->arg,x,&defect);
        ec_check(pthread_mutex_lock(&t->lock));
        c->notifying=0;
        if (out==EmDie || out==EmPipe) { defect.kind=out; em_raise(&g->result,defect); }
    }
    c->done=1; --g->active;
    if (failure && !g->background) {
        if (g->failed && g->result.kind!=EmPipe) em_append(&g->result.notes,x);
        else {
            g->failed=g->closed=1;
            if (!g->external || x.kind==EmDie) em_raise(&g->result,x);
            else g->failed=0;
            em_forward_locked(g,0);
        }
    }
    if (x.kind==EmPipe) em_raise(&g->result,x);
    ec_check(pthread_cond_broadcast(&t->changed));
    ec_check(pthread_mutex_unlock(&t->lock));
}
static inline LaunchState em_join(EmGroup *g, LaunchState body) {
    EmTree *t=g->tree;
    ec_check(pthread_mutex_lock(&t->lock));
    g->releasing=g->closed=1;
    if (!g->failed || body.kind==EmPipe) {
        if (g->result.kind==EmDie && body.kind==EmDie) {
            LaunchState merged=em_clone_state(body);
            em_append(&merged.notes,g->result);
            em_notes_destroy(&g->result.notes);
            g->result=merged;
        } else em_raise(&g->result,body);
    }
    else if (body.kind==EmDie && g->result.kind!=EmPipe &&
             (g->result.kind!=EmDie || body.primary!=g->result.primary))
        em_append(&g->result.notes,body);
    if (!g->background || body.kind==EmInterrupt || body.kind==EmPipe)
        em_forward_locked(g,body.kind==EmInterrupt && !g->failed);
    ec_check(pthread_cond_broadcast(&t->changed));
    while (g->active) ec_check(pthread_cond_wait(&t->changed,&t->lock));
    em_detach_locked(g);
    LaunchState out=g->result;
    g->result.notes=(OrderedNotes){0};
    if (!g->failed && g->external)
        em_raise(&out,(LaunchState){.kind=EmInterrupt});
    ec_check(pthread_mutex_unlock(&t->lock));
    return out;
}

/* Intrusive, scheduler-owned FIFO nodes, one per outstanding operation. */
typedef struct EmOp { unsigned id; int value; struct EmOp *next; } EmOp;
typedef struct { EmOp *head,*tail; } EmQueue;
static inline void em_push(EmQueue *q, EmOp *op) {
    if (!op->id) abort();
    op->next=NULL;
    if (q->tail) q->tail->next=op;
    else q->head=op;
    q->tail=op;
}
static inline EmOp *em_remove(EmQueue *q,unsigned id) {
    EmOp *prev=NULL;
    for (EmOp *p=q->head;p;prev=p,p=p->next) if (p->id==id) {
        if (prev) prev->next=p->next;
        else q->head=p->next;
        if (p==q->tail) q->tail=prev;
        p->next=NULL;
        return p;
    }
    return NULL;
}
typedef struct {
    pthread_mutex_t lock;
    pthread_cond_t done;
    EmQueue calls,yields;
    unsigned producer,caller;
    Bool closing, cleaned, terminal, started;
    LaunchState result;
    EmAction cleanup;
    void *arg;
} Generator;
typedef enum { EmWait, EmInput, EmYield, EmReplay, EmClosed } EmStep;
static inline EmStep em_step(Generator *g, EmOp *call, EmOp *yield, EmOp *out) {
    ec_check(pthread_mutex_lock(&g->lock));
    EmStep step=EmWait;
    if (g->closing) step=EmClosed;
    else {
        if (call) em_push(&g->calls,call);
        if (yield && !g->terminal) em_push(&g->yields,yield);
        EmOp *p=g->calls.head;
        if (p && g->terminal && !g->cleaned) step=EmWait;
        else if (p && g->terminal) {
            em_remove(&g->calls,p->id);
            g->producer=g->caller=0;
            *out=*p; step=EmReplay;
        } else if (p && g->producer) {
            *out=(EmOp){g->producer,p->value,NULL};
            g->producer=g->caller=0; step=EmInput;
        } else if (p && g->yields.head) {
            EmOp *y=em_remove(&g->yields,g->yields.head->id);
            em_remove(&g->calls,p->id);
            g->producer=y->id; g->caller=p->id;
            *out=(EmOp){p->id,y->value,NULL}; step=EmYield;
        }
        if (p && !g->terminal) g->started=1;
    }
    ec_check(pthread_mutex_unlock(&g->lock));
    return step;
}
static inline void em_interrupt_call(Generator *g,unsigned id) {
    ec_check(pthread_mutex_lock(&g->lock));
    if (!em_remove(&g->calls,id) && id==g->caller) g->producer=g->caller=0;
    ec_check(pthread_mutex_unlock(&g->lock));
}
static inline EmOp *em_interrupt_yield(Generator *g,unsigned id) {
    ec_check(pthread_mutex_lock(&g->lock));
    EmOp *op=em_remove(&g->yields,id);
    ec_check(pthread_mutex_unlock(&g->lock));
    return op;
}
static inline void em_gen_end(Generator *g, Bool close, LaunchState result) {
    ec_check(pthread_mutex_lock(&g->lock));
    if (!close && g->closing) {
        ec_check(pthread_mutex_unlock(&g->lock));
        return;
    }
    Bool owner=!g->closing && !g->terminal;
    if (close) g->closing=1;
    else if (owner) { g->terminal=1; g->result=em_clone_state(result); }
    g->producer=g->caller=0;
    if (owner) {
        Bool run=g->started;
        g->started=0; /* Cleanup ownership is claimed exactly once. */
        ec_check(pthread_mutex_unlock(&g->lock));
        if (run && g->cleanup) g->cleanup(g->arg);
        ec_check(pthread_mutex_lock(&g->lock));
        g->cleaned=1;
        ec_check(pthread_cond_broadcast(&g->done));
    }
    while (!g->cleaned) ec_check(pthread_cond_wait(&g->done,&g->lock));
    ec_check(pthread_mutex_unlock(&g->lock));
}

typedef struct HostPin {
    struct HostPin *previous;
    size_t size;
    unsigned char bytes[];
} HostPin;
typedef enum { Pending, Queued, Drained } EmPhase;
typedef enum { Accepted, TestContinue } EmAcceptance;
typedef enum { EmCancel, EmLaunchEnd, EmExhaustion } EmTrigger;
typedef void (*EmDeliver)(void *, Bool, const void *, size_t);
typedef struct {
    HostTask key;
    uint64_t launch;
    unsigned expected, depth;
    EmPhase phase;
    Bool canceled;
    HostPin *pins;
    EmAction cancel;
    void *arg;
    EmDeliver waiter;
} EmRecord;
typedef struct EmMessage {
    struct EmMessage *next;
    EmRecord *record;
    void *data;
    size_t size;
    unsigned tag;
} EmMessage;
typedef struct {
    pthread_mutex_t lock;
    pthread_t owner;
    EmRecord *records;
    uint32_t count;
    unsigned width;
    EmMessage *head,*tail;
    Bool test_mode, test_failed;
    size_t defects;
    unsigned notifying;
    size_t live, pins, buffers;
} EmHost;
static inline void em_account(EmHost *h,size_t *category,int delta) {
#if defined(EMELA_LEAK_CHECK) && EMELA_LEAK_CHECK
    if (delta<0 && (!h->live || (category && !*category))) abort();
    h->live+=delta;
    if (category) *category+=delta;
#else
    (void)h; (void)category; (void)delta;
#endif
}
static inline void em_host_init(EmHost *h, EmRecord *table,uint32_t count,
                                unsigned width,Bool test) {
    if ((width!=32 && width!=64) || (width==32 && count>0xfffff) || !count) abort();
    *h=(EmHost){.records=table,.count=count,.width=width,.owner=pthread_self(),.test_mode=test};
    ec_check(pthread_mutex_init(&h->lock,NULL));
    for (uint32_t i=0;i<count;++i)
        table[i]=(EmRecord){.key={i+1,0},.phase=Drained};
}
static inline EmRecord *em_lookup(EmHost *h,HostTask k) {
    if (!k.record_id || k.record_id>h->count) return NULL;
    EmRecord *r=&h->records[k.record_id-1];
    return r->key.generation==k.generation && r->phase!=Drained ? r : NULL;
}
typedef struct { const void *data; size_t size; Bool string; } EmArg;
static inline void em_unpin(EmHost *h,HostPin *p) {
    while (p) {
        HostPin *prev=p->previous;
        free(p); em_account(h,&h->pins,-1); p=prev;
    }
}
typedef enum { EmRegistered, EmEmbeddedNul, EmTableFull, EmNoMemory, EmInvalidArg } EmRegisterError;
static inline HostTask em_register_checked(EmHost *h,uint64_t launch,unsigned tag,
                                   EmDeliver waiter,void *arg,const EmArg *args,size_t n,
                                   EmRegisterError *error) {
    HostTask k={0};
    *error=EmInvalidArg;
    if (n && !args) return k;
    for (size_t i=0;i<n;++i) {
        EmArg a=args[i];
        if (a.size>SIZE_MAX-sizeof(HostPin)-1 ||
            (a.size && !a.data)) return k;
        if (a.size && a.string && memchr(a.data,0,a.size)) {
            *error=EmEmbeddedNul;
            return k;
        }
    }
    *error=EmTableFull;
    ec_check(pthread_mutex_lock(&h->lock));
    for (uint32_t i=0;i<h->count;++i) {
        EmRecord *r=&h->records[i];
        if (r->phase!=Drained || r->depth) continue;
        HostPin *pins=NULL;
        for (size_t j=0;j<n;++j) {
            EmArg a=args[j];
            HostPin *p=malloc(sizeof *p+a.size+1);
            if (!p) { *error=EmNoMemory; em_unpin(h,pins); goto exit_register; }
            em_account(h,&h->pins,1);
            p->previous=pins; p->size=a.size;
            if (a.size) memcpy(p->bytes,a.data,a.size);
            p->bytes[a.size]=0; pins=p;
        }
        *error=EmRegistered;
        k=r->key;
        if (!em_advance(&k,h->width)) abort();
        *r=(EmRecord){.key=k,.launch=launch,.expected=tag,.pins=pins,.arg=arg,.waiter=waiter};
        em_account(h,NULL,1);
        break;
    }
exit_register:
    ec_check(pthread_mutex_unlock(&h->lock));
    return k;
}
static inline HostTask em_register(EmHost *h,uint64_t launch,unsigned tag,
                                   EmDeliver waiter,void *arg,const EmArg *args,size_t n) {
    EmRegisterError error;
    return em_register_checked(h,launch,tag,waiter,arg,args,n,&error);
}
static inline EmAcceptance em_complete(EmHost *h,HostTask k,unsigned tag,void *data,size_t size) {
    if (!data && size) abort();
    EmMessage *m=malloc(sizeof *m);
    if (!m) abort();
    ec_check(pthread_mutex_lock(&h->lock));
    EmRecord *r=em_lookup(h,k);
    if (!r || r->phase!=Pending) {
        if (!h->test_mode) abort();
        ++h->defects; h->test_failed=1; r=NULL;
    } else r->phase=Queued;
    *m=(EmMessage){NULL,r,data,size,tag};
    if (h->tail) h->tail->next=m;
    else h->head=m;
    h->tail=m;
    em_account(h,NULL,1);
    if (data) em_account(h,&h->buffers,1);
    ec_check(pthread_mutex_unlock(&h->lock));
    return r ? Accepted : TestContinue;
}
/* Called with lock held, returns unlocked. */
static inline void em_notify_unlock(EmHost *h,EmRecord *r) {
    EmAction fn=NULL;
    void *arg=NULL;
    Bool owner=pthread_equal(h->owner,pthread_self())!=0;
    if (r && r->phase==Pending && r->canceled && r->cancel) {
        fn=r->cancel; arg=r->arg; r->cancel=NULL; ++r->depth;
        if (owner) ++h->notifying;
    }
    ec_check(pthread_mutex_unlock(&h->lock));
    if (fn) {
        fn(arg);
        ec_check(pthread_mutex_lock(&h->lock));
        --r->depth;
        if (owner) --h->notifying;
        ec_check(pthread_mutex_unlock(&h->lock));
    }
}
static inline void em_on_cancel(EmHost *h,HostTask k,EmAction fn) {
    ec_check(pthread_mutex_lock(&h->lock));
    EmRecord *r=em_lookup(h,k);
    if (r && r->phase==Pending) r->cancel=fn;
    em_notify_unlock(h,r);
}
static inline void em_cancel(EmHost *h,HostTask k,EmTrigger trigger) {
    if (trigger!=EmCancel && trigger!=EmLaunchEnd && trigger!=EmExhaustion) abort();
    ec_check(pthread_mutex_lock(&h->lock));
    EmRecord *r=em_lookup(h,k);
    if (r) { r->canceled=1; r->waiter=NULL; }
    em_notify_unlock(h,r);
}
static inline void em_host_drop(EmHost *h,HostTask k) { em_cancel(h,k,EmLaunchEnd); }
static inline Bool em_drain(EmHost *h,uint64_t launch) {
    if (!pthread_equal(h->owner,pthread_self()) || h->notifying) abort();
    Bool work=0;
    ec_check(pthread_mutex_lock(&h->lock));
    while (h->head) {
        work=1;
        EmMessage *m=h->head;
        h->head=m->next;
        if (!h->head) h->tail=NULL;
        EmRecord *r=m->record;
        EmDeliver fn=NULL;
        void *arg=NULL,*copy=NULL;
        Bool bad=0;
        if (r) {
            if (r->launch==launch && !r->canceled) fn=r->waiter;
            arg=r->arg; bad=r->expected!=m->tag;
            if (fn && !bad && m->size) {
                copy=malloc(m->size);
                if (!copy) abort();
                memcpy(copy,m->data,m->size);
                em_account(h,NULL,1);
            }
            em_unpin(h,r->pins); r->pins=NULL;
            r->waiter=NULL; r->phase=Drained;
            em_account(h,NULL,-1);
        }
        size_t size=bad ? 0 : m->size;
        if (m->data) { free(m->data); em_account(h,&h->buffers,-1); }
        free(m); em_account(h,NULL,-1);
        if (fn) {
            ec_check(pthread_mutex_unlock(&h->lock));
            fn(arg,bad,copy,size);
            ec_check(pthread_mutex_lock(&h->lock));
            if (copy) { free(copy); em_account(h,NULL,-1); }
        }
    }
    ec_check(pthread_mutex_unlock(&h->lock));
    return work;
}
static inline Bool em_run_ready_drain(EmHost *h,ReadyContext ctx,uint64_t launch) {
    ReadyOutcome outcome=em_run_ready(ctx);
    if (!pthread_equal(h->owner,pthread_self()) || h->notifying || outcome==AbortHostApiViolation) {
        fputs("HostApiViolation\n",stderr); abort();
    }
    return outcome==LegalReenter && em_drain(h,launch);
}
#endif
