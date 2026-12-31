/* Simulate a small address space, an interrupted write, and short writes. */
#define EM_CONSTS 0
#define EM_ARGS 1
#define _GNU_SOURCE 1
#define _DARWIN_C_SOURCE 1
#include <unistd.h>
#include <errno.h>
#include <assert.h>
#include <sys/mman.h>
#include <string.h>

static unsigned char seen[8];
static int calls;

static ssize_t partial(int fd, const void *data, size_t n) {
  assert(fd == 1);
  if (!calls++) { errno = EINTR; return -1; }
  assert(calls <= 5 && n >= 2);
  memcpy(seen + (calls - 2) * 2, data, 2);
  return 2;
}

static void *limited(void *p, size_t n, int prot, int flags, int fd, off_t off) {
  if (n > (64u << 20)) { errno = ENOMEM; return MAP_FAILED; }
  return mmap(p, n, prot, flags, fd, off);
}

#define write partial
#define mmap limited
#include "runtime.c"
#undef write
#undef mmap

static int em_main(Word *sp) {
  assert(em_stack_end - sp <= (32u << 20) / 8);
  assert(em_capacity <= (64u << 20) / 8);
  EM_TEXT(data, "12345678");
  em_write(1, (Word)&data);
  assert(calls == 5 && !memcmp(seen, "12345678", 8));
  return 0;
}
