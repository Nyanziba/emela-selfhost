/* Simulate what a system can refuse: a large address space, more memory, large pages, a write of all bytes,
   and to open or to close a file at the first attempt. And simulate machines with more memory and with less. */
#define EM_CONSTS 0
#define EM_ARGS 1
#define _GNU_SOURCE 1
#define _DARWIN_C_SOURCE 1
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <spawn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>

static unsigned char seen[8];
static int calls;

static ssize_t partial(int fd, const void *data, size_t n) {
  if (fd != 1) return write(fd, data, n);
  if (!calls++) { errno = EINTR; return -1; }
  assert(calls <= 5 && n >= 2);
  memcpy(seen + (calls - 2) * 2, data, 2);
  return 2;
}

/* How many bytes a page has. A test can say that it is more than the system has. */
static size_t larger_page;
static size_t page_size(void) { return larger_page ? larger_page : (size_t)sysconf(_SC_PAGESIZE); }
static size_t whole(size_t n) { return (n + page_size() - 1) / page_size() * page_size(); }

/* The most bytes that were asked for. The system has no more than `piece` in one piece, which begins `shift`
   behind a multiple of 2 MiB. */
static size_t most, piece = 64u << 20, shift;
/* Where the last piece begins and ends. Only its start or its end can go back. */
static char *from, *to;
/* In the middle of a piece of 128 MiB the addresses get more than 48 bits. This is how often one came back. */
static const uintptr_t far = ((uintptr_t)1 << 48) - (64u << 20);
static int far_back;
static void *limited(void *p, size_t n, int prot, int flags, int fd, off_t off) {
  const size_t large = 2u << 20;
  if (n > most) most = n;
  if (n == 128u << 20) return (void *)far;
  if (n > piece) { errno = ENOMEM; return MAP_FAILED; }
  char *all = mmap(p, whole(n) + large, prot, flags, fd, off);
  assert(all != MAP_FAILED);
  from = all + (shift - (uintptr_t)all) % large;
  to = from + whole(n);
  if (from > all) assert(!munmap(all, (size_t)(from - all)));
  assert(!munmap(to, large - (size_t)(from - all)));
  return from;
}
static int giving_back(void *p, size_t n) {
  if ((uintptr_t)p == far && n == 128u << 20) { ++far_back; return 0; }
  char *start = p, *end = start + whole(n);
  assert(start == from || end == to);
  if (start == from) from = end; else to = start;
  return munmap(p, whole(n));
}

/* How many bytes more can be made writable. Those of the far piece are not there. */
static size_t left = SIZE_MAX;
static int refusing(void *p, size_t n, int prot) {
  if (n > left || (uintptr_t)p == far) { errno = ENOMEM; return -1; }
  left -= n;
  return mprotect(p, n, prot);
}

/* How many pages of memory the machine has, or -1 if the system does not tell. At first it has 13 more than
   48 GiB, or than a multiple of that if the pages are larger than 4 KiB. */
static long pages = (3L << 22) + 13;
static long tell(int name) {
  if (name == _SC_PAGESIZE) return (long)page_size();
  return name == _SC_PHYS_PAGES ? pages : sysconf(name);
}

/* How many bytes of data the program may have. The system does not tell if it is 0. */
static rlim_t data_limit = RLIM_INFINITY;
static int data_bytes(int what, struct rlimit *limit) {
  assert(what == RLIMIT_DATA);
  if (!data_limit) { errno = EPERM; return -1; }
  limit->rlim_cur = data_limit;
  return 0;
}

/* How often the heap asked for large pages, and where the last time. The system does not have to give them. */
static int advices;
static char *advised;
static size_t advised_bytes;
#if defined __linux__ && defined MADV_HUGEPAGE
static const int has_large_pages = 1;
static int advise(void *p, size_t n, int advice) {
  assert(advice == MADV_HUGEPAGE);
  ++advices;
  advised = p;
  advised_bytes = n;
  return -1;
}
#else
static const int has_large_pages = 0;
#endif

static int is_interrupted;
static int interrupt(void) {
  if (!is_interrupted) return 0;
  is_interrupted = 0;
  errno = EINTR;
  return 1;
}

static int late_error;
static int closing(int fd) {
  int rc = close(fd);
  if (!late_error) return rc;
  errno = late_error;
  late_error = 0;
  return -1;
}

#define write partial
#define mmap limited
#define munmap giving_back
#define mprotect refusing
#define madvise advise
#define sysconf tell
#define getrlimit data_bytes
#define close closing
#define open(...) (interrupt() ? -1 : open(__VA_ARGS__))
#define opendir(path) (interrupt() ? NULL : opendir(path))
#include "runtime.c"
#undef write
#undef mmap
#undef munmap
#undef mprotect
#undef madvise
#undef sysconf
#undef getrlimit
#undef close
#undef open
#undef opendir

/* Makes an object that nobody keeps. */
static void waste(size_t words) { em_new(words)[0] = EM_HEAD(-1, (words - 1) * 8); }

/* Adds an object of 3 words to a list. It has the number of those that were there. */
static void keep(Word *sp) {
  Word *p = em_new(3);
  p[0] = EM_HEAD(1, 2);
  p[1] = em_small(sp[0] == EM_SMALL(0) ? 0 : (uint32_t)em_field(sp[0], 0) + 1);
  p[2] = sp[0];
  sp[0] = (Word)p;
}

static void check(Word list) {
  uint32_t n = (uint32_t)em_field(list, 0) + 1;
  EM_FOR_LIST(c, list) assert(n && em_field(c, 0) == em_small(--n));
  assert(!n);
}

/* Wastes so many words and polls after each step. The result is how many it was for a collection. */
static size_t churn(Word *sp, size_t words, size_t step, size_t size) {
  size_t collections = 1;
  for (size_t i = 0; i < words; i += step) {
    if (em_due) {
      em_collect(sp);
      ++collections;
    }
    for (size_t j = 0; j < step; j += size) waste(size);
  }
  return words / collections;
}

/* Makes at least so many holes of this size, until the run is full. */
static void holes(Word *sp, size_t count, size_t size) {
  for (size_t i = 0; i < count || (size_t)(em_end - em_next) >= size + 3; ++i) {
    waste(size);
    keep(sp);
  }
}

/* Makes one hole that is not next to another, and fills the run with others. */
static void hole(Word *sp, size_t size, size_t others) {
  em_next = em_end;
  keep(sp);
  waste(size);
  keep(sp);
  holes(sp, 0, others);
}

/* Something alive at the end, and this much room behind it. */
static void limit(Word *sp, size_t room) {
  em_next = em_end;
  keep(sp);
  em_end = em_next;
  em_top = (size_t)(em_next - em_heap);
  em_capacity = em_limit = em_top + room;
  em_collect(sp + 1);
}

/* The words in 1 MiB, and in the address space that the heap got. */
static const size_t mega = (1u << 20) / 8;
static size_t capacity;

/* An empty heap with a limit, and a system that has so many bytes for it. */
static void empty(Word *sp, size_t bytes) {
  sp[0] = EM_SMALL(0);
  em_unlimited = 0;
  em_capacity = em_limit = capacity;
  em_writable = 0;
  left = bytes;
  em_collect(sp);
  assert(!em_top);
}

/* The heap is nearly full before the first collection. */
static void start(Word *sp) {
  capacity = em_capacity;
  assert(em_stack_end - sp <= (32u << 20) / 8);
  assert(capacity <= (64u << 20) / 8 && em_budget == 64 * mega);
  sp[0] = em_array_zero(sp, capacity - 1025);
  churn(sp + 1, 6000, 3, 3);
}

/* The heap asks for twice the memory of the machine, and at least for 64 GiB. It is 1 TiB if nobody tells.
   Here all of that is refused, and then it gets the largest power of two that the system has. */
static void heap_bytes(void) {
  /* To place large pages it asks for 2 MiB more. */
  const size_t asked = most - (has_large_pages ? 2u << 20 : 0);
  assert(em_capacity == (64u << 20) / 8 && !em_unlimited);
  /* Both the stacks and the heap got a piece that is no use. */
  assert(far_back == 2);
#ifdef EM_HEAP_LIMIT
  /* It does not ask for more than an address can reach. */
  const size_t limit = EM_HEAP_LIMIT;
  assert(asked == (limit >> 48 ? (size_t)1 << 47 : limit));
#else
  static const size_t gib[][2] = {{0, 1024}, {1, 64}, {32, 64}, {33, 66}, {96, 192}, {6144, 12288}};
  const size_t page = (size_t)sysconf(_SC_PAGESIZE);
  assert(asked == 2 * page * (size_t)pages);
  for (size_t i = 0; i < sizeof gib / sizeof *gib; ++i) {
    pages = (long)((gib[i][0] << 30) / page);
    assert(em_heap_bytes() == gib[i][1] << 30);
  }
  pages = -1;
  assert(em_heap_bytes() == (size_t)1 << 40);
#endif
}

/* Nobody limits the memory if the heap has 64 GiB, and the data can have as much or the system does not tell. */
static void has_enough(void) {
  const size_t enough = (size_t)64 << 30;
  assert(em_has_enough(enough) && !em_has_enough(enough - 1));
  data_limit = enough;
  assert(em_has_enough(enough) && !em_has_enough(enough - 1));
  data_limit = enough - 1;
  assert(!em_has_enough(enough) && !em_has_enough(2 * enough));
  data_limit = 0;
  assert(em_has_enough(enough));
  data_limit = RLIM_INFINITY;
}

/* Reserves a heap of so many bytes, and looks at whether it has all of them and no page more. */
static void reserve(size_t bytes, int asks) {
  const size_t page = page_size();
  const int old = advices;
  char *heap = em_reserve_heap(bytes);
  assert(heap == from && heap + whole(bytes) == to && advices == old + asks);
  /* All but the first 256 KiB is for large pages, and the first of them begins where the system can have one. */
  if (asks) {
    assert(advised == heap + (256u << 10) && (uintptr_t)advised % (2u << 20) == 0);
    assert(advised_bytes == bytes - (256u << 10));
  }
  assert(!mprotect(heap, page, PROT_READ | PROT_WRITE));
  assert(!mprotect(heap + (bytes - 1) / page * page, page, PROT_READ | PROT_WRITE));
  heap[0] = heap[bytes - 1] = 1;
  assert(!giving_back(heap, bytes) && from == to);
}

/* If nobody limits the memory, the heap asks for large pages, and the system needs what it takes to place them. */
static void large_pages(void) {
  const size_t large = 2u << 20, bytes = (size_t)64 << 30, right = large - (256u << 10);
  assert(!advices);
  /* It is the same with pages of 64 KiB. Each system can do as if it had these. */
  for (int i = 0; i < 2; ++i) {
    const size_t page = page_size();
    /* With the one in the middle nothing is too much at the start. */
    const size_t shifts[] = {0, page, right - page, right, right + page, large - page};
    for (size_t j = 0; j < sizeof shifts / sizeof *shifts; ++j) {
      shift = shifts[j];
      piece = SIZE_MAX;
      em_unlimited = 0;
      reserve(bytes, 0);
      em_unlimited = 1;
      reserve(bytes, has_large_pages);
      reserve(bytes + 8, has_large_pages);
      reserve(bytes + page, has_large_pages);
      /* The system has just what the heap needs, or a bit more. */
      piece = bytes + 8;
      reserve(piece, 0);
      piece = bytes + large - 1;
      reserve(bytes, 0);
    }
    larger_page = 65536;
  }
  larger_page = shift = 0;
  piece = bytes - 8;
  assert(em_reserve_heap(bytes) == MAP_FAILED);
}

/* All of a large page is writable before its first use if nobody limits the memory. The first one begins 256 KiB
   after the start. The heap never asks for 2 MiB more than it needs. */
static void whole_pages(Word *sp) {
  const size_t before = mega / 4, large = 2 * mega;
  empty(sp, SIZE_MAX);
  em_unlimited = 1;
  for (size_t size = 1000; em_top + size + 2 * large < capacity; size += size / 8) {
    const size_t old = em_writable;
    *sp = em_array_zero(sp, (uint32_t)size);
    ++sp;
    size_t end = em_top <= before ? em_top : before + (em_top - before + large - 1) / large * large;
    assert(em_writable >= end && (em_writable == old || em_writable < em_top + large));
  }
  /* What fits into a hole needs no more. */
  sp[-2] = EM_SMALL(0);
  em_collect(sp);
  const size_t top = em_top, old = em_writable;
  em_array_zero(sp, 4 * mega);
  assert(em_top == top && em_writable == old && em_unlimited);
}

static void system_memory(Word *sp) {
  const size_t page = (size_t)sysconf(_SC_PAGESIZE);
  /* There is just enough for a small object, for a large one, or for two. */
  empty(sp, page);
  sp[0] = em_int64(7);
  assert(em_long(sp[0]) == 7 && !left);
  empty(sp, (3u << 20) + page);
  sp[0] = em_array_zero(sp, 3 * mega + page / 8 - 1);
  assert(em_top == em_writable && !left);
  empty(sp, 7u << 19);
  sp[0] = em_array_zero(sp, 3 * mega - 1);
  sp[1] = em_array_zero(sp + 1, mega / 2 - 1);
  assert(em_top == em_writable && !left);
  /* All of it is asked for at once. */
  empty(sp, 2u << 20);
  em_array_zero(sp, 3 * mega / 4);
  assert(em_writable == 2 * mega && em_limit == capacity && !left);
  /* A large object has no room before it, also if it needed a collection. */
  empty(sp, 2u << 20);
  em_array_zero(sp, mega - 1);
  sp[0] = em_array_zero(sp, 5 * mega / 4 - 1);
  assert(sp[0] == (Word)em_heap && em_top == 5 * mega / 4);
  /* Nobody seems to limit the memory, and then the system refuses more. From then on there is a limit. */
  empty(sp, 9u << 18);
  em_unlimited = 1;
  em_collect(sp);
  sp[0] = em_array_zero(sp, 5 * mega / 4);
  assert(!em_unlimited && em_writable == 2 * mega && em_limit == em_writable && em_budget == mega);
  sp[1] = em_array_zero(sp + 1, mega / 2);
  assert(sp[1] == sp[0] + (5 * mega / 4 + 1) * sizeof(Word));
  left = SIZE_MAX;
  em_collect(sp);
  assert(!em_unlimited && em_limit == capacity && em_budget == capacity / 2);
  /* Small ones get what a large one leaves. */
  empty(sp, 7u << 19);
  sp[0] = em_array_zero(sp, 3 * mega - 1);
  assert(churn(sp + 1, 8 * mega, 2, 2) >= mega / 6);
  /* There is more again, and that is just enough for a large object, or for a small one. */
  left = 3u << 18;
  sp[1] = em_array_zero(sp + 1, 5 * mega / 4 - 1);
  assert(em_size(sp[0]) == 3 * mega - 1 && em_top == em_writable && !left);
  left = page;
  waste(page / 8);
  assert(em_top == em_writable && !left);
  /* After 4 MiB there is no more, and that is enough. */
  empty(sp, 4u << 20);
  sp[0] = em_int64(7);
  churn(sp + 1, 2 * capacity, 2, 2);
  assert(em_long(sp[0]) == 7 && em_limit == 4 * mega && !left);
  /* With less room there are more collections, but not one at each poll. */
  for (size_t room = mega / 2; room >= 1024; room /= 2) {
    em_collect(sp);
    sp[0] = em_array_zero(sp, 4 * mega - room - 1);
    assert(churn(sp + 1, 16 * room, 2, 2) >= room / 3);
    churn(sp + 1, 16 * room, room / 3, 2);
  }
  /* The heap grows again when the system has more: after a collection, or to get room for an object. */
  for (int i = 0; i < 2; ++i) {
    em_collect(sp);
    assert(em_limit == 4 * mega && !em_top);
    left = SIZE_MAX;
    if (i) em_array_zero(sp, 4 * mega); else em_collect(sp);
    assert(em_limit == capacity && em_half == (i ? 2 * mega : capacity / 2));
    empty(sp, 4u << 20);
    em_array_zero(sp, 4 * mega - 1);
  }
  /* After a collection there seems to be room behind the last object. That is too little, and so are 16 of
     17 holes. */
  empty(sp, 24u << 20);
  for (int i = 1; i <= 33; ++i) {
    size_t size = i % 2 == 0 ? 512 : i < 33 ? mega : 3 * mega / 2;
    sp[i] = em_array_zero(sp + i, (uint32_t)size - 1);
  }
  sp[34] = em_array_zero(sp + 34, (uint32_t)(24 * mega - em_top) - 1);
  em_collect(sp + 35);
  Word last = sp[33];
  for (int i = 1; i <= 33; i += 2) sp[i] = EM_SMALL(0);
  left = 1u << 20;
  assert(em_array_zero(sp + 35, 3 * mega / 2 - 1) == last && !left);
  /* What is alive is at the end of all that could be reserved. */
  empty(sp, SIZE_MAX);
  sp[1] = em_array_zero(sp + 1, capacity / 4 * 3 - 1);
  sp[0] = em_array_zero(sp + 2, capacity / 4 - 1);
  assert(em_top == capacity);
  churn(sp + 1, 2 * capacity, 2, 2);
  churn(sp + 1, 2 * capacity, capacity / 4 + 2, 2);
  assert(em_size(sp[0]) == capacity / 4 - 1);
}

/* Makes objects of this size without a poll until there is no room for more. The result is how many. */
static size_t fill(size_t size) {
  size_t n = 0;
  for (em_next = em_end; em_next_run(size); ++n) waste(size);
  return n;
}

/* Uses all of this room without a poll. Nothing may be left, and nothing may be used twice. */
static void use(Word *sp, size_t room) {
  for (size_t i = 0; i < room; i += 3) keep(sp);
  check(sp[0]);
  assert(em_next == em_end && em_top <= em_limit && !em_next_run(3));
}

static void fragments(Word *sp) {
  /* Most holes are too small, and there is a large one. */
  empty(sp, SIZE_MAX);
  holes(sp, 50000, 2);
  hole(sp, 8000, 2);
  limit(sp, 0);
  assert(churn(sp + 1, 200000, 3, 3) >= 3000);
  check(sp[0]);
  /* There are only small ones, and these are enough. */
  sp[1] = em_array_zero(sp + 1, 7999);
  em_collect(sp + 2);
  assert(churn(sp + 2, 1000000, 2, 2) >= 30000);
  churn(sp + 2, 1000000, 20000, 2);
  check(sp[0]);
  /* Most holes are too small, and there is some room behind them. */
  empty(sp, SIZE_MAX);
  holes(sp, 1000, 64);
  limit(sp, 2050);
  assert(churn(sp + 1, 100000, 100, 100) >= 500);
  empty(sp, SIZE_MAX);
  holes(sp, 50000, 2);
  limit(sp, 8192);
  assert(churn(sp + 1, 100000, 3, 3) >= 4000);
  /* Only one has enough room, for a few objects or for a single one. */
  empty(sp, SIZE_MAX);
  holes(sp, 2000, 2);
  hole(sp, 32, 2);
  limit(sp, 0);
  assert(churn(sp + 1, 3000, 3, 3) >= 12);
  check(sp[0]);
  for (size_t size = 32; size <= 64; size *= 2) {
    empty(sp, SIZE_MAX);
    holes(sp, 1000, size);
    hole(sp, 100, size);
    limit(sp, 0);
    churn(sp + 1, 1000, 100, 100);
    check(sp[0]);
  }
  /* Two have enough, for the two objects that are made before the next poll. */
  empty(sp, SIZE_MAX);
  holes(sp, 1000, 64);
  for (int i = 0; i < 2; ++i) hole(sp, 100, 64);
  limit(sp, 0);
  churn(sp + 1, 2000, 200, 100);
  check(sp[0]);
  /* Only one has enough room for an object, and not for two. */
  empty(sp, SIZE_MAX);
  holes(sp, 1000, 2);
  hole(sp, 5, 2);
  limit(sp, 0);
  churn(sp + 1, 300, 3, 3);
  check(sp[0]);
  /* Those with enough room are behind many that are nearly long enough. */
  empty(sp, SIZE_MAX);
  holes(sp, 200000, 16);
  holes(sp, 50000, 23);
  limit(sp, 0);
  assert(churn(sp + 1, 1000000, 23, 23) >= 500000);
  check(sp[0]);
  /* With enough room behind the last object only 16 are tried. It need not be the largest part. */
  for (size_t count = 15; count <= 16; ++count) {
    for (size_t size = 0; size <= 3000; size += 3000) {
      empty(sp, SIZE_MAX);
      for (size_t i = 0; i < count; ++i) hole(sp, 16, 2);
      hole(sp, 23, 2);
      if (size) hole(sp, size, 2);
      limit(sp, 1000);
      waste(23);
      assert((em_limit - em_top == 1000) == (count < 16));
    }
  }
  /* All are tried before a run would leave less than half of it. Just half is enough. */
  for (uint32_t size = 250; size <= 300; size += 50) {
    empty(sp, SIZE_MAX);
    holes(sp, 1000, 16);
    holes(sp, 1000, 23);
    limit(sp, 2000);
    em_array_zero(sp + 1, size - 1);
    assert(churn(sp + 1, 23000, 23, 23) == 23000);
    assert(em_limit - em_top == (size == 250 ? 1000 : 1200));
    check(sp[0]);
  }
  /* It takes no longer if many have the same size. */
  empty(sp, SIZE_MAX);
  holes(sp, 100000, 64);
  limit(sp, 0);
  assert(churn(sp + 1, 3000000, 64, 64) == 3000000);
  check(sp[0]);
  /* The largest one is not for an object that fits into another. */
  empty(sp, SIZE_MAX);
  holes(sp, 1000, 16);
  hole(sp, 23, 16);
  hole(sp, 30, 16);
  limit(sp, 0);
  assert(fill(23) == 2);
  check(sp[0]);
  em_collect(sp + 1);
  waste(23);
  assert(fill(30) == 1);
  check(sp[0]);
  /* Those that are too short for one object are there for others, and nobody collects for that. */
  empty(sp, SIZE_MAX);
  holes(sp, 1000, 16);
  hole(sp, 24, 2);
  hole(sp, 31, 2);
  limit(sp, 0);
  waste(24);
  assert(churn(sp + 1, 6400, 16, 16) == 6400);
  check(sp[0]);
  for (size_t size = 16; size <= 24; size += 8) {
    empty(sp, SIZE_MAX);
    holes(sp, 1000, size);
    holes(sp, 1000, 40 - size);
    hole(sp, 31, 16);
    limit(sp, 0);
    waste(31);
    assert(fill(24) >= 1000 && fill(16) >= 1000);
    check(sp[0]);
  }
  /* What is behind the last object is only for what fits into no hole. */
  empty(sp, SIZE_MAX);
  holes(sp, 1000, 16);
  holes(sp, 1000, 23);
  limit(sp, 31);
  assert(churn(sp + 1, 11500, 23, 23) == 11500 && em_limit - em_top == 31);
  check(sp[0]);
  /* Small objects that stay do not use up the holes for larger ones. */
  empty(sp, SIZE_MAX);
  holes(sp, 1000, 23);
  holes(sp, 1000, 16);
  hole(sp, 31, 2);
  limit(sp, 0);
  waste(31);
  for (int i = 1; i <= 900; ++i) sp[i] = em_array_zero(sp + i, 15);
  em_collect(sp + 901);
  assert(churn(sp + 901, 11500, 23, 23) == 11500);
  check(sp[0]);
  /* More than half is left, but not enough for the next object. */
  for (uint32_t size = 100; size <= 1000; size *= 10) {
    empty(sp, SIZE_MAX);
    holes(sp, 1000, 2);
    hole(sp, size, 2);
    limit(sp, 0);
    for (int i = 0; i < 9; ++i) {
      em_array_zero(sp + 1, size / 5 * 2 - 1);
      em_array_zero(sp + 1, size / 5 * 4 - 1);
    }
    check(sp[0]);
  }
  /* A hole gets full, or what is behind the last object. */
  for (size_t room = 0; room <= 150; room += 150) {
    empty(sp, SIZE_MAX);
    holes(sp, 1000, 2);
    if (!room) hole(sp, 150, 2);
    limit(sp, room);
    use(sp, 150);
  }
  empty(sp, SIZE_MAX);
}

/* A number below n. */
static size_t some(size_t n) {
  static uint64_t x = 88172645463325252u;
  x ^= x << 13;
  x ^= x >> 7;
  x ^= x << 17;
  return (size_t)(x % n);
}

/* Most sizes are small, or come more than once, or are next to a power of 2. */
static size_t some_size(void) {
  size_t power = (size_t)16 << some(8);
  switch (some(4)) {
    case 0: return 2 + some(80);
    case 1: return power - 2 + some(5);
    case 2: return power + some(power);
    default: return 300 + 7 * some(20);
  }
}

/* Makes holes and uses them, and compares each that is found with all that are there. Lists that became
   trees have the smallest one. */
static void sizes(Word *sp) {
  enum { PLACES = 800 };
  static struct { Word *p; size_t n; } all[PLACES];
  empty(sp, SIZE_MAX);
  sp[0] = em_array_zero(sp, PLACES * 8192);
  for (int turn = 0; turn < 200000; ++turn) {
    for (unsigned i = 0; i < 64; ++i) {
      if (turn == 1000) em_sort_holes(i);
      assert(!em_holes[i] == !(em_nonempty >> i & 1));
    }
    size_t place = some(PLACES), best = PLACES;
    /* There are more and more of them for a while, and then fewer. No two are next to each other. */
    if (turn < 1000 || (!all[place].n && some(10) < (turn / 5000 % 2 ? 2 : 8))) {
      if (all[place].n) continue;
      all[place].p = em_heap + 8192 * place + 2;
      all[place].n = some_size();
      em_free_run(all[place].p, all[place].n);
      continue;
    }
    size_t need = some_size(), wanted = need + some(3) * some(40), length = wanted;
    for (size_t i = 0; i < PLACES; ++i) {
      if (all[i].n < need) continue;
      int is_small = all[i].n < 16, was_small = best < PLACES && all[best].n < 16;
      if (best == PLACES || is_small < was_small || (is_small == was_small && all[i].n < all[best].n)) best = i;
    }
    Word *p = em_take_hole(need, &length);
    if (best == PLACES) {
      assert(!p && length == wanted);
      continue;
    }
    size_t n = all[best].n;
    place = (size_t)(p - em_heap) / 8192;
    assert(p == all[place].p && all[place].n == n && length == (n < wanted ? n : wanted));
    memset(p, 255, length * sizeof(Word));
    /* What is left of a hole is one too. */
    all[place].p += length;
    all[place].n = n - length > 1 ? n - length : 0;
  }
  empty(sp, SIZE_MAX);
}

static void files(Word *sp) {
  EM_TEXT(path, "fault.data");
  EM_TEXT(here, ".");
  EM_TEXT(data, "12345678");
  Word file = (Word)&path;
  is_interrupted = 1;
  assert(em_write_file(file, (Word)&data, 0600) && !is_interrupted);
  is_interrupted = 1;
  assert(em_read_chunks(sp, file) != EM_SMALL(0) && !is_interrupted);
  is_interrupted = 1;
  assert(em_is_dir((Word)&here) && !is_interrupted);
  late_error = EIO;
  assert(!em_write_file(file, (Word)&data, 0600) && !late_error);
  late_error = EINTR;
  assert(em_write_file(file, (Word)&data, 0600) && !late_error);
  assert(em_remove(file));
  em_write(1, (Word)&data);
  assert(calls == 5 && !memcmp(seen, "12345678", 8));
}

static int em_main(Word *sp) {
  alarm(60);
  heap_bytes();
  has_enough();
  large_pages();
  start(sp);
  whole_pages(sp);
  system_memory(sp);
  fragments(sp);
  sizes(sp);
  files(sp);
  return 0;
}
