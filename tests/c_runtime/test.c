#define EM_CONSTS 7
#define EM_ARGS 2
#include "runtime.c"
#include <assert.h>
#include <signal.h>
#include <time.h>

#define NIL EM_SMALL(0)
#define TEXT(s) ((Word)&(const struct { Word head; char text[sizeof(s)]; }){ EM_HEAD(-1, sizeof(s) - 1), s })
#define SAME(v, s) assert(em_same_text((v), TEXT(s)))

/* The words in 1 MiB. */
static const size_t mega = (1u << 20) / 8;

static Word pair(Word a, Word b) {
  Word *p = em_new(3);
  p[0] = EM_HEAD(1, 2);
  p[1] = a;
  p[2] = b;
  return (Word)p;
}

static Word fresh(Word *sp, const char *s) {
  return em_copy_text(sp, s, strlen(s), 0);
}

static RWord next(Word *sp) {
  (void)sp;
  return (RWord){em_words[0], EM_JUMP};
}

static void values(Word *sp) {
  em_words[0] = em_small(-1);
  em_longs[0] = UINT64_MAX;
  em_reals[1] = -0.0;
  em_next_call = next;
  RWord r = em_next_call(sp);
  assert(r.e == 1 && r.v == EM_SMALL(UINT32_MAX));
  assert(EM_LIKELY(em_is_object((Word)sp)) && !em_is_object(NIL));
  assert(!EM_UNLIKELY(em_is_object(r.v)));
  assert(em_order(0, UINT32_MAX) == 0 && em_order(4, 4) == 1 && em_order(4, 3) == 2);
  assert(em_compare(em_small(INT32_MIN), NIL) == -1);
  assert(em_compare(NIL, pair(NIL, NIL)) == -1);
  Word lo = em_int64(INT64_MIN), hi = em_uint64(em_longs[0]);
  assert(em_size(lo) == 8 && em_long(lo) == UINT64_C(1) << 63);
  assert(em_compare(lo, em_int64(-1)) == -1 && em_compare(hi, em_uint64(1)) == 1);
  assert(em_compare(hi, em_uint64(-1)) == 0 && em_share(lo) == lo);
  double nan = em_from_bits(UINT64_C(0xfff8000000000001));
  assert(em_bits(nan) == UINT64_C(0x7ff8000000000000));
  assert(em_of_real(nan) == em_of_real(NAN));
  assert(em_bits(em_real(em_of_real(em_reals[1]))) == UINT64_C(1) << 63);
  assert(em_compare(em_of_real(nan), em_of_real(INFINITY)) == 1);
  assert(em_compare(em_of_real(-INFINITY), em_of_real(nan)) == -1);
  assert(em_compare(em_of_real(-0.0), em_of_real(0.0)) == 0);
  assert(em_compare(em_of_real(-5.0), em_of_real(-2.0)) == -1);
  assert(em_float_min(nan, 3) == 3 && em_float_min(3, nan) == 3);
  assert(isnan(em_float_max(nan, 3)) && isnan(em_float_max(3, nan)));
  assert(isnan(em_float_min(nan, nan)) && isnan(em_float_max(nan, nan)));
  assert(signbit(em_float_min(-0.0, 0.0)) && !signbit(em_float_max(0.0, -0.0)));
  assert(em_float_min(4, 2) == 2 && em_float_max(2, 4) == 4);
  static const Word fixed[] = { EM_HEAD(7 | EM_SHARED, 2), NIL, EM_SMALL(3) };
  Word *p = em_new(3);
  p[0] = EM_HEAD(7, 2);
  p[1] = NIL;
  p[2] = EM_SMALL(3);
  assert(em_share((Word)fixed) == (Word)fixed && em_marked((Word)fixed));
  assert(em_tag((Word)fixed) == 7 && em_compare((Word)fixed, (Word)p) == 0);
  assert(!em_marked((Word)p) && em_marked(em_share((Word)p)));
  assert(em_compare(pair(lo, NIL), pair(em_int64(0), NIL)) == -1);
  assert(em_compare(pair(lo, NIL), (Word)fixed) == -1);
  assert(em_share(NIL) == NIL && em_share(em_of_real(nan)) == em_of_real(nan));
}

static void texts(Word *sp) {
  SAME(em_join(sp, 0, NULL), "");
  SAME(em_concat(sp, NIL), "");
  SAME(em_slice(sp, TEXT("a"), 1, 1), "");
  SAME(em_of_bytes(sp, NIL), "");
  SAME(em_of_words_rev(sp, NIL), "");
  SAME(em_of_chunks(sp, NIL), "");
  sp[0] = fresh(sp, "abcdefgh");
  assert(em_share(sp[0]) == sp[0] && em_byte(sp[0], 7) == 'h');
  assert(em_compare(sp[0], TEXT("abcdefgh")) == 0);
  assert(em_compare(sp[0], TEXT("abcdefghi")) == -1);
  assert(em_compare(TEXT("x\xff"), TEXT("x\x7f")) == 1);
  assert(!em_same_text(sp[0], TEXT("abcdefgH")));
  Word inputs[] = {TEXT(""), sp[0], TEXT("1"), TEXT("2"), sp[0]};
  SAME(em_join(sp + 1, 5, inputs), "abcdefgh12abcdefgh");
  SAME(em_slice(sp + 1, sp[0], 1, 7), "bcdefg");
  SAME(em_concat(sp, pair(sp[0], pair(TEXT("!"), NIL))), "abcdefgh!");
  Word list = pair(em_small(0), pair(em_small(255), NIL));
  SAME(em_of_chunks(sp, pair(list, pair(NIL, pair(list, NIL)))), "\0\xff\0\xff");
  SAME(em_of_bytes(sp, pair(em_small(257), NIL)), "\x01");
  SAME(em_of_words_rev(sp, pair(em_small(0x68676665), pair(em_small(0x64636261), NIL))), "abcdefgh");
  sp[0] = fresh(sp, "abcdefgh");
  for (int i = 0; i < 20; ++i)
    sp[0] = em_join(sp, 2, (Word[]){sp[0], sp[0]});
  assert(em_size(sp[0]) == 8388608);
  SAME(em_slice(sp, sp[0], 8388600, 8388608), "abcdefgh");
}

static void arrays(Word *sp) {
  static const Word fixed[] = {EM_HEAD(EM_SHARED, 3), EM_SMALL(-1), EM_SMALL(3), EM_SMALL(3)};
  Word a = (Word)fixed;
  assert(em_share(a) == a && em_array_scan(a, EM_SMALL(3)) == 1);
  assert(em_dense_sum32(a, 7) == 12 && em_dense_and32(a, 5) == 1);
  assert(em_dense_or32(a, 0) == UINT32_MAX && em_dense_xor32(a, 7) == ~7u);
  sp[0] = em_array_copy(sp, a);
  assert(em_array_same(a, sp[0]) && !em_marked(sp[0]));
  assert(em_dense_inc32(a, sp[0]) == sp[0] && em_field(sp[0], 0) == NIL);
  assert(!em_array_same(a, sp[0]) && em_field(sp[0], 1) == EM_SMALL(4));
  assert(em_dense_copy_words(a, sp[0]) == sp[0] && em_array_same(a, sp[0]));
  sp[1] = em_array_zero(sp + 1, 3);
  assert(em_field(sp[1], 2) == NIL && em_array_scan(sp[1], EM_SMALL(1)) == UINT32_MAX);
  assert(em_dense_not_bool(sp[1], sp[0]) == sp[0] && em_field(sp[0], 2) == EM_SMALL(1));
  sp[0] = em_array_slice(sp, a, 0, 2);
  assert(em_compare(sp[0], a) == -1);
  sp[1] = em_array_fill(sp + 1, EM_SMALL(3), 1);
  assert(em_array_same(em_array_append(sp, sp[0], sp[1]), a));
  sp[0] = em_array_from_list(sp, NIL);
  assert(!em_size(sp[0]) && !em_array_same(sp[0], a));
  assert(em_array_scan(sp[0], NIL) == UINT32_MAX && em_dense_sum32(sp[0], 8) == 8);
  assert(em_array_same(em_array_append(sp, sp[0], a), a));
  assert(!em_size(em_array_fill(sp, NIL, -1)));
  assert(!em_size(em_array_slice(sp, a, 3, 3)));
  assert(!em_size(em_array_zero(sp, 0)));
  Word text = fresh(sp, "kept");
  Word list = pair(text, pair(text, NIL));
  Word b = em_array_from_list(sp, list);
  SAME(em_field(b, 1), "kept");
  b = em_array_fill(sp, b, 4);
  b = em_array_copy(sp, b);
  SAME(em_field(em_field(b, 3), 0), "kept");
}

static int quiet_calls;
static Word quiet(Word *sp) {
  assert(!sp);
  ++quiet_calls;
  return EM_SMALL(8);
}

static void operations(Word *sp) {
  const uint32_t least = UINT32_C(1) << 31, minus = UINT32_MAX;
  const uint64_t lowest = UINT64_C(1) << 63, below = UINT64_MAX;
  assert(em_div(-7u, 2) == -3u && em_rem(-7u, 2) == minus && em_div(7, minus) == -7u);
  assert(em_div(least, minus) == least && em_rem(least, minus) == 0);
  assert(em_udiv(-7u, 2) == 0x7ffffffc && em_urem(-7u, 2) == 1 && em_udiv(5, minus) == 0);
  assert(em_div64(-7ull, 2) == -3ull && em_rem64(-7ull, 2) == below);
  assert(em_div64(lowest, below) == lowest && em_rem64(lowest, below) == 0);
  assert(em_udiv64(below, 2) == lowest - 1 && em_urem64(below, 2) == 1);
  assert(em_shl(3, 31) == least && em_shl(3, 32) == 0 && em_shl(3, INT32_MAX) == 0);
  assert(em_shr(least, 31) == minus && em_shr(least, 32) == minus && em_shr(5, 99) == 0);
  assert(em_ushr(least, 31) == 1 && em_ushr(least, 32) == 0);
  assert(em_shl64(3, 63) == lowest && em_shl64(3, 64) == 0);
  assert(em_shr64(lowest, 63) == below && em_shr64(lowest, 64) == below && em_shr64(5, 64) == 0);
  assert(em_ushr64(lowest, 63) == 1 && em_ushr64(lowest, 64) == 0);
  assert(em_order_int(minus, 0) == 0 && em_order_int(4, 4) == 1 && em_order_int(0, least) == 2);
  assert(em_order_long(below, 0) == 0 && em_order_long(0, lowest) == 2);
  assert(em_order_ulong(below, 0) == 2 && em_order_ulong(7, 7) == 1);

  Word list = em_make2(EM_HEAD(1, 2), EM_SMALL(3), NIL);
  Word all = em_make4(EM_HEAD(5, 4), list, em_make1(EM_HEAD(1, 1), NIL), em_make3(EM_HEAD(0, 3), NIL, NIL, list), EM_SMALL(6));
  assert(em_size(all) == 4 && em_tag(all) == 5 && em_field(all, 0) == list && em_field(all, 3) == EM_SMALL(6));
  assert(em_size(em_field(all, 1)) == 1 && em_field(em_field(all, 2), 2) == list);
  static const Word fixed[] = { EM_FIXED(1, 2), EM_SMALL(3), NIL };
  assert(em_marked((Word)fixed) && em_compare((Word)fixed, list) == 0);
  assert(em_share_if(list, all) == all && !em_marked(all));
  assert(em_share_if((Word)fixed, all) == all && em_marked(all) && !em_marked(list));
  sp[0] = em_array_zero(sp, 3);
  em_put(sp[0], 2, EM_SMALL(4));
  assert(em_field(sp[0], 1) == NIL && em_field(sp[0], 2) == EM_SMALL(4));

  assert(em_quiet_const(6) == EM_SMALL(8) && em_quiet_const(6) == EM_SMALL(8));
  assert(quiet_calls == 1 && em_consts[6].state == 2);
}

/* Counts down in a circle of tail calls. Each lap starts another circle. With a sanitizer the locals
   may be in another place than the frame. */
#define HERE ((size_t)__builtin_frame_address(0))
static size_t least_address;
static RSmall down(Word *sp, uint32_t n, uint32_t inner);
static RSmall down_again(Word *sp) {
  return down(sp, (uint32_t)em_words[0], (uint32_t)em_words[1]);
}
static __attribute__((noinline)) RSmall down(Word *sp, uint32_t n, uint32_t inner) {
  volatile char here = 0;
  if (HERE < least_address) least_address = HERE;
  if (!n) return (RSmall){ 7, 0 };
  if (inner) {
    RSmall r;
    EM_CIRCLE(r, RSmall, down(sp, inner, 0), sp);
    assert(r.v == 7 && !r.e);
  }
  if (EM_UNLIKELY(--em_turns < 0)) {
    em_words[0] = em_small(n - 1);
    em_words[1] = em_small(inner);
    em_next_call = (RWord (*)(Word *))(void (*)(void))down_again;
    return (RSmall){ 0, EM_JUMP };
  }
  RSmall r = down(sp, n - 1, inner);
  return here ? (RSmall){ 0, 1 } : r;
}

static void circles(Word *sp) {
  least_address = HERE;
  RSmall r;
  EM_CIRCLE(r, RSmall, down(sp, 1000000, 0), sp);
  assert(r.v == 7 && !r.e);
  EM_CIRCLE(r, RSmall, down(sp, 3000, 300), sp);
  assert(r.v == 7 && !r.e);
  assert(HERE - least_address < 512 * 1024);
  em_turns = EM_TURNS;
}

static int calls[6];
static Word ok(Word *sp) {
  ++calls[0];
  assert(em_consts[0].state == 1 && em_guard);
  em_turns = 5;
  return fresh(sp, "saved");
}
static Word bad(Word *sp) {
  ++calls[1];
  em_turns = 7;
  em_panic(fresh(sp, "bad"));
}
static Word outer(Word *sp) { ++calls[2]; return em_const(sp, 1); }
static Word self(Word *sp) { ++calls[3]; return em_const(sp, 3); }
static Word left(Word *sp) { ++calls[4]; return em_const(sp, 5); }
static Word right(Word *sp) { ++calls[5]; return em_const(sp, 4); }
EM_TEXT(name_a, "A");
EM_TEXT(name_b, "B");
static struct EmConst em_consts[EM_CONSTS + 1] = {
  {0, (Word)&name_a, ok, 0}, {0, (Word)&name_b, bad, 0},
  {0, (Word)&name_a, outer, 0}, {0, (Word)&name_a, self, 0},
  {0, (Word)&name_a, left, 0}, {0, (Word)&name_b, right, 0},
  {0, (Word)&name_a, quiet, 0}, {0}
};

static void caught(Word *sp, int i, const char *message) {
  struct EmGuard g;
  em_open(&g);
  if (_setjmp(g.at) == 0) {
    if (i == -1) em_panic_zero();
    if (i == -2) em_panic_shift(INT32_MIN);
    if (i == -3) em_panic_shift(-1);
    em_const(sp, (uint32_t)i);
    assert(0);
  }
  assert(em_guard == g.before && em_turns == g.turns);
  assert(em_size(em_what) == strlen(message) && !memcmp(em_bytes(em_what), message, strlen(message)));
  em_collect(sp);
}

/* Nobody uses the message any more once the defect has been handled. */
static void a_message_is_not_kept(Word *sp) {
  em_collect(sp);
  size_t budget = em_budget;
  struct EmGuard g;
  em_open(&g);
  if (_setjmp(g.at) == 0) {
    Word *p = em_take(sp, 1u << 19, NULL, 0);
    p[0] = EM_HEAD(-1, ((1u << 19) - 1) * 8);
    em_panic((Word)p);
  }
  em_collect(sp);
  assert(em_budget == budget);
}

static void defects(Word *sp) {
  assert(!em_guard && em_turns == EM_TURNS && em_consts[0].state == 0);
  struct EmGuard g;
  em_open(&g);
  if (_setjmp(g.at) == 0) {
    em_turns = 31;
    SAME(em_const(sp, 0), "saved");
    assert(em_consts[0].state == 2 && em_guard == &g && em_turns == 31);
    em_collect(sp);
    SAME(em_const(sp, 0), "saved");
    assert(calls[0] == 1);
    for (int i = 0; i < 2; ++i) {
      caught(sp, 3, "const A refers to itself while being evaluated");
      caught(sp, 4, "const A refers to itself while being evaluated");
      caught(sp, 5, "const B refers to itself while being evaluated");
      assert(!em_consts[3].state && !em_consts[4].state && !em_consts[5].state);
      caught(sp, 2, "while evaluating const A: while evaluating const B: bad");
      caught(sp, 1, "while evaluating const B: bad");
      assert(em_consts[1].state == 3 && em_consts[2].state == 3);
      assert(em_guard == &g && em_turns == 31);
    }
    assert(calls[1] == 1 && calls[2] == 1 && calls[3] == 2 && calls[4] == 4 && calls[5] == 4);
    caught(sp, -1, "division by zero");
    caught(sp, -2, "negative shift amount: -2147483648");
    caught(sp, -3, "negative shift amount: -1");
    a_message_is_not_kept(sp);
    em_panic(fresh(sp, "outside"));
  }
  assert(!em_guard && em_turns == EM_TURNS);
  SAME(em_what, "outside");
  em_open(&g);
  em_close(&g);
  assert(!em_guard);
}

static void process(Word *sp) {
  assert(em_arg_count() == 3);
  SAME(em_program_path(sp), "./test");
  Word path = em_own_path(sp);
  uint32_t n = em_size(path);
  assert(n > 5 && em_byte(path, 0) == '/' && em_exists(path));
  SAME(em_slice(sp, path, n - 5, n), "/test");
  SAME(em_arg_at(sp, 0), "unit");
  SAME(em_arg_at(sp, 1), "");
  SAME(em_arg_at(sp, 2), "a b");
  SAME(em_arg_at(sp, 3), "");
  SAME(em_arg_at(sp, -1), "");
  em_write(UINT32_MAX, TEXT("ignored"));
  em_write(1, TEXT(""));
  signal(SIGCHLD, SIG_IGN);
  assert(em_run(TEXT("/bin/sh\0-c\0exit 37\0")) == 37);
  assert(em_run(TEXT("/bin/sh\0-c\0read line && test \"$line\" = input && printf child && printf err >&2\0")) == 0);
  assert(em_run(TEXT("/bin/sh\0-c\0kill -TERM $$\0")) == 128 + SIGTERM);
  assert(em_run(TEXT("sh\0-c\0exit 1\0")) == 127);
  assert(em_run(TEXT("/no/such/file\0")) == 127);
  assert(em_run(TEXT("")) == 127 && em_run(TEXT("/bin/sh")) == 127);
  assert(em_run(TEXT("/bin/sh\0-c\0test -z \"$1\" && test \"$2\" = 'a b\nc' && test \"$RT_VAR\" = yes\0sh\0\0a b\nc\0")) == 0);
}

static void files(Word *sp) {
  Word dir = TEXT("folder"), file = TEXT("folder/a b");
#ifdef __linux__
  assert(em_is_linux());
#else
  assert(!em_is_linux());
#endif
  assert(!em_exists(dir) && !em_is_dir(dir) && !em_remove(dir));
  assert(em_read_chunks(sp, file) == NIL && em_read_dir_chunks(sp, dir) == NIL);
  assert(!em_write_file(file, TEXT(""), 0644));
  assert(em_mkdir(dir) && !em_mkdir(dir) && em_exists(dir) && em_is_dir(dir));
  assert(em_write_file(file, TEXT(""), 0700));
  assert(em_exists(file) && !em_is_dir(file) && em_read_dir_chunks(sp, file) == NIL);
  assert(em_field(em_read_chunks(sp, file), 0) == NIL);
  sp[0] = fresh(sp, "01234567");
  for (int i = 0; i < 14; ++i) sp[0] = em_join(sp, 2, (Word[]){sp[0], sp[0]});
  sp[0] = em_join(sp, 2, (Word[]){sp[0], TEXT("end\0")});
  assert(em_write_file(file, sp[0], 0644));
  Word opt = em_read_chunks(sp + 1, file);
  assert(em_tag(opt) == 1);
  size_t n = em_size(sp[0]), chunks = 0;
  EM_FOR_LIST(c, em_field(opt, 0)) {
    Word data = em_field(c, 0);
    assert(n >= em_size(data));
    n -= em_size(data);
    assert(!memcmp(em_bytes(sp[0]) + n, em_bytes(data), em_size(data)));
    ++chunks;
  }
  assert(!n && chunks > 1);
  opt = em_read_dir_chunks(sp, dir);
  assert(em_tag(opt) == 1);
  int found = 0;
  EM_FOR_LIST(c, em_field(opt, 0)) {
    Word data = em_field(c, 0);
    for (size_t i = 0; i < em_size(data);) {
      const unsigned char *p = em_bytes(data) + i;
      size_t len = p[16] + 256u * p[17];
      assert(len >= 20 && i + len <= em_size(data) && p[0]);
      if (!strcmp((const char *)p + (em_is_linux() ? 19 : 21), "a b")) {
        if (!em_is_linux()) assert(p[18] == 3 && !p[19]);
        ++found;
      }
      i += len;
    }
  }
  assert(found == 1);
  /* A path with a zero byte is none, also not that of the file whose path ends there. */
  Word cut = TEXT("folder/a b\0c"), cut_dir = TEXT("folder\0");
  assert(!em_exists(cut) && !em_remove(cut) && !em_write_file(cut, TEXT("x"), 0600));
  assert(em_read_chunks(sp, cut) == NIL && em_field(em_read_chunks(sp, file), 0) != NIL);
  assert(!em_exists(cut_dir) && !em_is_dir(cut_dir) && em_read_dir_chunks(sp, cut_dir) == NIL);
  assert(!em_mkdir(TEXT("folder/x\0")) && !em_exists(TEXT("folder/x")));
  assert(!chmod("folder", 0));
  if (geteuid()) {
    assert(!em_exists(file) && !em_is_dir(dir));
    assert(em_read_chunks(sp, file) == NIL && em_read_dir_chunks(sp, dir) == NIL);
    assert(!em_write_file(file, TEXT("x"), 0600) && !em_remove(file));
  }
  assert(!chmod("folder", 0700));
  assert(em_remove(file) && !em_remove(dir) && !rmdir("folder"));
}

static void holes(Word *sp) {
  em_collect(sp);
  Word *hole = em_new(3);
  sp[0] = pair(EM_SMALL(9), NIL);
  em_collect(sp + 1);
  assert(em_new(3) == hole);
  assert(em_field(sp[0], 0) == EM_SMALL(9));
  Word *closure = em_new(3);
  closure[0] = EM_HEAD(0xfffe, 2);
  closure[1] = (Word)hole;
  closure[2] = sp[0];
  sp[0] = (Word)closure;
  em_collect(sp + 1);
  assert(em_new(3) == hole);
  assert(em_field(em_field(sp[0], 1), 0) == EM_SMALL(9));
  em_collect(sp);
  assert(!em_top);
#ifdef EM_GC_STRESS
  assert(em_due && closure[0] == UINT64_MAX);
#endif
}

static void split_hole(Word *sp) {
  Word before = em_array_zero(sp, 4095);
  sp[0] = before;
  sp[0] = em_array_fill(sp + 1, EM_SMALL(7), 512);
  em_collect(sp + 1);
  Word first = em_array_zero(sp + 1, 1023);
  assert(first == before);
  sp[1] = first;
  Word rest = em_array_zero(sp + 2, 3071);
  assert(rest == before + 1024 * 8);
  assert(em_field(sp[0], 511) == EM_SMALL(7));
  em_collect(sp);
  assert(!em_top);
}

/* The wide holes are used first, in the order of their addresses, then the small ones, then new
   memory. */
static void order_of_holes(Word *sp) {
  static const size_t sizes[] = {3, 20, 24, 40};
  Word *hole[4];
  em_collect(sp);
  sp[0] = NIL;
  for (int i = 0; i < 4; ++i) {
    hole[i] = em_new(sizes[i]);
    sp[0] = pair(em_small(i), sp[0]);
  }
  em_collect(sp + 1);
  size_t top = em_top;
  assert(em_new(3) == hole[1] && em_new(17) == hole[1] + 3);
  assert(em_new(3) == hole[2]);
  assert(em_new(24) == hole[3] && em_new(16) == hole[3] + 24);
  assert(em_new(3) == hole[0]);
  assert(em_new(3) == em_heap + top);
  for (int i = 3; i >= 0; --i) {
    assert(em_field(sp[0], 0) == em_small(i));
    sp[0] = em_field(sp[0], 1);
  }
  em_collect(sp);
  assert(!em_top);
}

/* A hole that fits behind many that are too short is only looked for when the heap cannot grow. */
static void short_holes(Word *sp) {
  Word *fits = NULL;
  em_collect(sp);
  sp[0] = NIL;
  for (int i = 0; i < 40; ++i) {
    fits = em_new(i < 39 ? 17 : 30);
    sp[0] = pair(em_small(i), sp[0]);
  }
  em_collect(sp + 1);
  size_t top = em_top, capacity = em_capacity;
  assert(em_new(30) == em_heap + top);
  em_collect(sp + 1);
  assert(em_top == top);
  em_capacity = em_limit = top;
  assert(em_new(30) == fits);
  size_t length = 31;
  assert(!em_reserve_run(31, &length));
  em_capacity = em_limit = capacity;
  em_collect(sp);
  assert(!em_top);
}

/* The next collection is later if there is more to look at: a stack, what is alive, or a heap that ends
   far away. It is when all of the budget is taken. If somebody limits the memory, it is always as late as it can
   be. */
static void budgets(Word *sp) {
  const int unlimited = em_unlimited;
  em_unlimited = 1;
  em_collect(sp);
  const size_t least = 64 * ((size_t)(sp - em_stack) + EM_CONSTS) + mega, much = 512 * mega;
  assert(!em_top && em_budget == least && em_next_budget(much, 0) == 2 * much + 64 * mega);
  em_charge(least - 1);
  assert(!em_full);
  em_charge(1);
  assert(em_full);
  for (int i = 0; i < 1000; ++i) sp[i] = NIL;
  em_collect(sp + 1000);
  assert(em_budget == least + 64 * 1000);
  sp[0] = em_array_zero(sp, 999);
  em_collect(sp + 1);
  assert(em_top == 1000 && em_budget == least + 64 * 1001 + 1000 / 4);
  sp[0] = em_array_zero(sp, 999999);
  sp[1] = em_array_zero(sp + 1, 1999);
  sp[0] = NIL;
  em_collect(sp + 2);
  assert(em_top > 1000000 && em_budget == least + 64 * 2002 + em_top / 4);
  em_unlimited = 0;
  em_collect(sp + 2);
  assert(em_budget == 2 * 2000 + 64 * mega);
  em_unlimited = unlimited;
  em_collect(sp);
  assert(!em_top);
}

/* How far apart two addresses are if only their lower 12 bits count. */
static Word distance(Word a, Word b) {
  Word forward = (a - b) % 4096;
  return forward < 2048 ? forward : 4096 - forward;
}

/* One after the other large arrays begin at different places of 4 KiB, and their items at a multiple of 64
   bytes. That takes less than 4 KiB for each, and the next array of the same size fits into the hole that one
   leaves. */
static void places(Word *sp, uint32_t size) {
  const size_t words = size + 1;
  for (int i = 0; i < 64; ++i) {
    sp[i] = em_array_zero(sp + i, size);
    assert(i || em_used == em_top);
    assert((sp[i] + 8) % 64 == 0 && (!i || sp[i] >= sp[i - 1] + words * 8));
    for (int j = i < 4 ? 0 : i - 4; j < i; ++j) assert(distance(sp[i], sp[j]) >= 512);
  }
  assert(em_top < 64 * (words + 512));
  for (int i = 1; i < 64; i += 2) sp[i] = NIL;
  em_collect(sp + 64);
  const size_t top = em_top;
  for (int i = 1; i < 63; i += 2) sp[i] = em_array_zero(sp + 64, size);
  for (int i = 0; i < 63; ++i) assert(em_size(sp[i]) == size);
  assert(em_top == top);
}

/* If somebody limits the memory, there is no room between them. */
static void limits(Word *sp) {
  static const uint32_t sizes[] = {4096, 4351, 6400, 16384};
  const int unlimited = em_unlimited;
  em_collect(sp);
  assert(!em_top);
  for (size_t k = 0; k < sizeof sizes / sizeof *sizes; ++k) {
    em_unlimited = 1;
    places(sp, sizes[k]);
    em_collect(sp);
    em_unlimited = 0;
    for (int i = 0; i < 4; ++i) {
      sp[i] = em_array_zero(sp + i, sizes[k]);
      assert(sp[i] == (Word)(em_heap + (size_t)i * (sizes[k] + 1)));
    }
    em_unlimited = unlimited;
    em_collect(sp);
    assert(!em_top);
  }
}

/* More objects wait at the same time than there is room for in the ring, and most are found more
   than once. */
static void wide(Word *sp) {
  const uint32_t n = 300;
  em_collect(sp);
  sp[0] = em_array_fill(sp, NIL, n);
  for (int pass = 0; pass < 2; ++pass) {
    uint32_t seed = 1;
    for (uint32_t i = 0; i < n; ++i) {
      if (!pass) ((Word *)sp[0])[1 + i] = em_array_fill(sp + 1, NIL, n);
      Word row = em_field(sp[0], i);
      for (uint32_t j = 0; j < n; ++j) {
        seed = seed * 1103515245u + 12345u;
        uint32_t k = seed >> 8;
        Word other = i ? em_field(em_field(sp[0], k % i), k % n) : NIL;
        if (!pass) ((Word *)row)[1 + j] = pair(em_small(k), other);
        assert(em_field(em_field(row, j), 0) == em_small(k));
        assert(em_field(em_field(row, j), 1) == other);
      }
    }
    em_collect(sp + 1);
    assert(em_budget == 2 * (size_t)(1 + n + n * (1 + n) + 3 * n * n) + 64 * mega);
  }
  em_collect(sp);
  assert(!em_top);
}

static void garbage(Word *sp) {
  sp[0] = pair(EM_SMALL(17), NIL);
  size_t peak = 0;
  for (int i = 0; i < 20000000; ++i) {
    if (em_due) em_collect(sp + 1);
    pair(em_small(i), sp[0]);
    if (em_top > peak) peak = em_top;
  }
  assert(em_field(sp[0], 0) == EM_SMALL(17));
  const size_t enough = (em_unlimited ? 2 : 66) * mega;
  assert(peak <= enough && em_writable <= enough + 2 * mega);
  printf("garbage peak %zu bytes, writable %zu bytes\n", peak * 8, em_writable * 8);
}

static void deep(Word *sp) {
  const int count = 10000000;
  sp[0] = NIL;
  for (int i = 0; i < count; ++i) {
    if (em_due) em_collect(sp + 1);
    sp[0] = pair(em_small(i), sp[0]);
  }
  em_collect(sp + 1);
  assert(em_budget == 2 * (3 * (size_t)count) + 64 * mega);
  for (int i = count; i > 0; --i) {
    assert(em_field(sp[0], 0) == em_small(i - 1));
    sp[0] = em_field(sp[0], 1);
  }
  assert(sp[0] == NIL);
  em_collect(sp);
  assert(!em_top);
  for (int i = 0; i < 300000; ++i)
    sp[0] = pair(sp[0], pair(em_small(i), NIL));
  em_collect(sp + 1);
  for (int i = 300000; i > 0; --i) {
    assert(em_field(em_field(sp[0], 1), 0) == em_small(i - 1));
    sp[0] = em_field(sp[0], 0);
  }
  assert(sp[0] == NIL);
  sp[1] = NIL;
  for (int i = 0; i < 300000; ++i) {
    sp[0] = pair(em_small(i), sp[0]);
    sp[1] = pair(em_small(i), sp[1]);
  }
  em_collect(sp + 2);
  assert(em_compare(sp[0], sp[1]) == 0);
  sp[0] = em_array_fill(sp, pair(EM_SMALL(9), NIL), count);
  em_collect(sp + 1);
  assert(em_budget == 2 * ((size_t)count + 4) + 64 * mega);
  assert(em_field(em_field(sp[0], count - 1), 0) == EM_SMALL(9));
  em_collect(sp);
  assert(!em_top);
}

static double seconds(void) {
  struct timespec t;
  assert(!clock_gettime(CLOCK_MONOTONIC, &t));
  return t.tv_sec + t.tv_nsec * 1e-9;
}

static void bench(Word *sp) {
  double start = seconds();
  uint32_t total = 0;
  for (int j = 0; j < 20; ++j) {
    sp[0] = NIL;
    for (int i = 0; i < 1000000; ++i) {
      if (em_due) em_collect(sp + 1);
      sp[0] = pair(em_small(i), sp[0]);
    }
    EM_FOR_LIST(c, sp[0]) total += (uint32_t)em_field(c, 0);
  }
  printf("20 x 1M list build and sum %.3f s (%u)\n", seconds() - start, total);
  em_collect(sp);
  Word inputs[] = {TEXT("abcd"), TEXT("efgh"), TEXT("ijkl"), TEXT("mnop")};
  start = seconds();
  total = 0;
  for (int i = 0; i < 5000000; ++i) {
    Word result = em_join(sp, 4, inputs);
    total += em_byte(result, i % 16);
  }
  printf("5M joins of four texts %.3f s (%u)\n", seconds() - start, total);
}

static int em_main(Word *sp) {
  assert(em_arg_count() && em_budget == (em_unlimited ? mega + 64 * EM_CONSTS : 64 * mega));
  const char *mode = em_argv[1];
  if (!strcmp(mode, "unit")) {
    holes(sp);
    split_hole(sp);
    order_of_holes(sp);
    short_holes(sp);
    budgets(sp);
    limits(sp);
    wide(sp);
    values(sp);
    texts(sp);
    arrays(sp);
    operations(sp);
    circles(sp);
    process(sp);
    files(sp);
    defects(sp);
    em_write(1, TEXT("unit ok\n"));
  } else if (!strcmp(mode, "gc")) {
    garbage(sp);
    deep(sp);
  } else if (!strcmp(mode, "bench")) {
    bench(sp);
  } else if (!strcmp(mode, "limited")) {
    assert(!em_unlimited);
  } else if (!strcmp(mode, "panic")) {
    em_panic_zero();
  } else if (!strcmp(mode, "exit")) {
    em_exit(43);
  } else {
    struct EmGuard g;
    em_open(&g);
    if (_setjmp(g.at)) return 9;
    if (!strcmp(mode, "array")) em_array_zero(sp, EM_ARRAY_LIMIT + 1);
    if (!strcmp(mode, "text")) em_new_text(sp, EM_TEXT_LIMIT + 1, NULL, 0);
    if (!strcmp(mode, "append")) {
      static const Word a[] = {EM_HEAD(EM_SHARED, EM_ARRAY_LIMIT)};
      em_array_append(sp, (Word)a, (Word)a);
    }
    if (!strcmp(mode, "stack")) em_collect(em_stack_end + 1);
    if (!strcmp(mode, "heap")) em_new(SIZE_MAX);
    return 8;
  }
  return 0;
}
