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

/* Makes objects of so many words that nobody keeps. */
static void churn(Word *sp, size_t words) {
  for (size_t i = 0; i < words; i += 2) {
    if (em_due) em_collect(sp);
    em_int64(i);
  }
}

static void memory(Word *sp) {
  size_t capacity = em_capacity;
  assert(em_stack_end - sp <= (32u << 20) / 8);
  assert(capacity <= (64u << 20) / 8);
  /* After 4 MiB there is no more, and that is enough. */
  left = 4u << 20;
  sp[0] = em_int64(7);
  churn(sp + 1, 2 * capacity);
  assert(em_long(sp[0]) == 7 && em_capacity == em_writable && em_capacity == (4u << 20) / 8);
  /* What is alive is at the end of all that could be reserved. */
  left = SIZE_MAX;
  em_capacity = capacity;
  em_collect(sp);
  assert(!em_top);
  sp[0] = EM_SMALL(0);
  sp[1] = em_array_zero(sp + 1, capacity / 4 * 3 - 1);
  sp[0] = em_array_zero(sp + 2, capacity / 4 - 1);
  assert(em_top == capacity);
  churn(sp + 1, 2 * capacity);
  assert(em_size(sp[0]) == capacity / 4 - 1);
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
