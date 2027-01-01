/* Simulate what a system can refuse: a large address space, more memory, a write of all bytes, and to
   open or to close a file at the first attempt. */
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

static void *limited(void *p, size_t n, int prot, int flags, int fd, off_t off) {
  if (n > (64u << 20)) { errno = ENOMEM; return MAP_FAILED; }
  return mmap(p, n, prot, flags, fd, off);
}

/* How many bytes more can be made writable. */
static size_t left = SIZE_MAX;
static int refusing(void *p, size_t n, int prot) {
  if (n > left) { errno = ENOMEM; return -1; }
  left -= n;
  return mprotect(p, n, prot);
}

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
#define mprotect refusing
#define close closing
#define open(...) (interrupt() ? -1 : open(__VA_ARGS__))
#define opendir(path) (interrupt() ? NULL : opendir(path))
#include "runtime.c"
#undef write
#undef mmap
#undef mprotect
#undef close
#undef open
#undef opendir

/* Makes an object that nobody keeps. */
static void waste(size_t words) { em_new(words)[0] = EM_HEAD(-1, (words - 1) * 8); }

/* Adds an object of 3 words to a list. */
static void keep(Word *sp) {
  Word *p = em_new(3);
  p[0] = EM_HEAD(1, 2);
  p[1] = EM_SMALL(0);
  p[2] = sp[0];
  sp[0] = (Word)p;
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

/* Makes at least so many holes with something alive between them, until the run is full. */
static void holes(Word *sp, size_t count, size_t size) {
  for (size_t i = 0; i < count || (size_t)(em_end - em_next) >= size + 3; ++i) {
    waste(size);
    keep(sp);
  }
}

/* Something alive at the end, and this much room behind it. */
static void limit(Word *sp, size_t room) {
  em_next = em_end;
  keep(sp);
  em_end = em_next;
  em_top = (size_t)(em_next - em_heap);
  em_capacity = em_top + room;
  em_collect(sp + 1);
}

static void empty(Word *sp, size_t capacity) {
  sp[0] = EM_SMALL(0);
  em_capacity = capacity;
  em_collect(sp);
  assert(!em_top);
}

static void memory(Word *sp) {
  const size_t mega = (1u << 20) / 8;
  size_t capacity = em_capacity;
  assert(em_stack_end - sp <= (32u << 20) / 8);
  assert(capacity <= (64u << 20) / 8);
  /* There is just enough for one large object. */
  left = 7u << 19;
  sp[0] = em_array_zero(sp, 7 * mega / 2 - 1);
  assert(em_capacity == 7 * mega / 2 && !left);
  /* After 4 MiB there is no more, and that is enough. */
  left = 1u << 19;
  em_capacity = capacity;
  sp[0] = em_int64(7);
  churn(sp + 1, 2 * capacity, 2, 2);
  assert(em_long(sp[0]) == 7 && em_capacity == em_writable && em_capacity == 4 * mega && !left);
  /* With less room there are more collections, but not one at each poll. */
  for (size_t room = mega / 2; room >= 1024; room /= 2) {
    em_collect(sp);
    sp[0] = em_array_zero(sp, 4 * mega - room - 1);
    assert(churn(sp + 1, 16 * room, 2, 2) >= room / 3);
    churn(sp + 1, 16 * room, room / 3, 2);
  }
  /* What is alive is at the end of all that could be reserved. */
  left = SIZE_MAX;
  empty(sp, capacity);
  sp[1] = em_array_zero(sp + 1, capacity / 4 * 3 - 1);
  sp[0] = em_array_zero(sp + 2, capacity / 4 - 1);
  assert(em_top == capacity);
  churn(sp + 1, 2 * capacity, 2, 2);
  churn(sp + 1, 2 * capacity, capacity / 4 + 2, 2);
  assert(em_size(sp[0]) == capacity / 4 - 1);
  /* Most holes are too small, and there is a large one. */
  empty(sp, capacity);
  holes(sp, 50000, 2);
  em_array_zero(sp + 1, 19999);
  limit(sp, 0);
  assert(churn(sp + 1, 200000, 3, 3) >= 5000);
  /* There are only small ones, and these are enough. */
  sp[1] = em_array_zero(sp + 1, 19999);
  em_collect(sp + 2);
  assert(churn(sp + 2, 1000000, 2, 2) >= 30000);
  /* Most holes are too small, and there is some room behind them. */
  empty(sp, capacity);
  holes(sp, 1000, 64);
  limit(sp, 2050);
  assert(churn(sp + 1, 100000, 100, 100) >= 500);
  /* Only one has enough room. */
  empty(sp, capacity);
  holes(sp, 1000, 64);
  em_array_zero(sp + 1, 99);
  holes(sp, 0, 64);
  limit(sp, 0);
  for (int i = 0; i < 9; ++i) em_array_zero(sp + 1, 99);
  em_capacity = capacity;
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
  memory(sp);
  files(sp);
  return 0;
}
