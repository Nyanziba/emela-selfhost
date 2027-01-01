# The `native` target

`emelac build . --target native` writes the whole program as one C11 file and has the C compiler of the
system make the executable file from it, as the official compiler does. The machine code that `emelac`
writes itself has the names of the systems, and `machine` (`machine-target.md`). The two have nothing in
common behind the optimizer.

```sh
emelac build .        --target native               # target/emela/native/main.c and target/emela/native/main
emelac test .         --target native -o checks     # checks.c and checks
emelac build app.emel --target native -o app.c      # app.c only, for a C compiler somewhere else
```

## The C compiler

- `EMELA_CC` is the name or path of the C compiler, as it is for the official compiler. It is one name,
  without options. If it is empty or not set, the first of `cc`, `clang` and `gcc` in `PATH` is used.
- `EMELA_CC_ARGS` has more options, separated by white space. They come last.
- The command is `CC -std=c11 -O2 -ffp-contract=off -o OUT.N/OUT OUT.c -pthread -lm $EMELA_CC_ARGS`. The
  folder `OUT.N` is only there for this build. What was there under the name of the program stays until
  there is a new one that can take its place. On macOS the symbols for a debugger, `OUT.dSYM`, come with
  it. Whatever else the C compiler leaves in the folder is lost.
- If there is no C compiler, or it makes no program, the C file stays, and `emelac` says where it is and
  ends with exit code 1.
- `-o NAME` also writes `NAME.c`, and `-o NAME.c` writes only that. If there is a file with this name that
  `emelac` has not made, or a link, it stays, and that is an error. The files that it has made begin with a
  line that says so. An empty file counts as one of them, and so does one of the official compiler, whose C
  file has the same place in a project.
- Two builds at the same time need two names, because each of them writes its C file.

The file needs a 64-bit system with POSIX (macOS or Linux) and GCC or Clang. It includes only headers
of the system. By hand: `cc -std=c11 -O2 -ffp-contract=off -o main main.c -pthread -lm`.

## What it is made from

```
Core.Program ── IrPipeline (all targets) ──┬── WideCalls ── Codegen / X64Codegen ── Assembler ── Macho / Elf     `MachineOutput`
                                           ├── JsCodegen
                                           ├── WasmCodegen
                                           └── CCodegen ── the text of one C file ── the C compiler of the system
```

`CCodegen` starts from the same program as `WasmCodegen`. It knows nothing of registers, of frames in
bytes, of the packing of arguments (`WideCalls`) or of the limit of 4,000 slots.

| Module | |
| --- | --- |
| `CCodegen` | the file: declarations, objects that never change, consts, functions |
| `CModule` | what is in the file only once: the names of functions and consts, texts, fixed objects, function types |
| `CFunction` | one function: its variables, where the locals of the program are, the ways out of it |
| `CBody` | expressions and statements |
| `CMatch` | patterns |
| `CPrims` | operators and intrinsic functions |
| `CCode` | pieces of C: expressions that know how tight they bind, numbers, texts, names |
| `CFrame` | which words a function shows to the collector |
| `CRuntime` | the C code that every program has |
| `COutput` | writes the file and starts the C compiler |

`MachineOutput` has what only the targets with machine code need: `WideCalls`, the limit of the slots, the
assemblers, and the formats of executable files.

It shares `ValueKinds` (which values can be numbers of the machine), `CollectFacts` (which calls can
collect) and `TailCalls` (which tail calls go in circles) with other targets. These look at the program
only.

### The C11 output of IR v2

`Ir2C11Exit` with `Ir2C11Outline`, and `Ir2GeneralC11`, print functions of IR v2, not whole programs, and use
`runtime/emela_*.h`. They are there to try out the lowering of IR v2. They are no target, they are not
part of the compiler's executable file, and nothing of them is used by `--target native`, nor the other way
round: the runtime of this target is `CRuntime`, which is in the C file itself. IR v2 keeps its ways out
to C and to machine code apart in the same way (`runtime/IR_V2_README.md`).

## Values

`Word` is `uint64_t` and can hold any value. A word is never 0.

| Value | Word |
| --- | --- |
| `Int`, `UInt`, `UInt8`, `Bool`, `()`, a constructor without fields | bit 48 set, the number in the lower 32 bits, all other bits 0 |
| an object | its address. The upper 16 bits are 0 |
| `Float` | its bits with the upper 16 inverted. A NaN is always the one with the bits `0x7FF8000000000000`, so these are never 0 or 1 |

Where `ValueKinds` knows the type of a value, it is held as a number of C:

| Kind | C type | |
| --- | --- | --- |
| `Word` | `Word` | |
| `Small` | `uint32_t` | also an `Int`: `(int32_t)` is only written where the sign matters |
| `Real` | `double` | any NaN |
| `Long`, `ULong` | `uint64_t` | |

All arithmetic is done without a sign, so nothing overflows in the sense of C.

An object is an array of `uint64_t` at a multiple of 8. The first one is its head: the tag in the lower
32 bits and the size in the upper 32 bits.

| Object | Tag | Size | Then |
| --- | --- | --- | --- |
| constructor | its tag, 0 or more | number of fields | the fields as words |
| `Array` | 0 | number of elements | the elements as words |
| function value | `0xFFFE` | 1 + number of captures | the address of its C function, then the captures as words |
| `String`, `Bytes` | -1 | number of bytes | the bytes, filled up to a multiple of 8 |
| `Int64` | -3 | 8 | its 64 bits |
| `UInt64` | -4 | 8 | its 64 bits |

Only the lower 16 bits of a tag that is not negative are the tag. Bit 16 is the mark of `$ir.share`: an
array that has it is copied before it is changed. A list is `0` for `[]` and an object with the tag 1,
the head and the tail else.

The head and the words of an object are read and written as `uint64_t`, and the bytes of a text only as
`unsigned char` or with `memcpy` and `memcmp`, so the rules of C about aliases hold without
`-fno-strict-aliasing`.

Objects that never change (texts, literals, functions without captures) are `static const`: arrays of
`uint64_t`, or `struct { uint64_t head; char text[N]; }` for a text. Arrays and constructors among them
have the mark, so nobody ever writes to them.

## Functions

A function of the program is `static R f12_name(Word *sp, A a, B b, ..)`. `sp` is only there if there can
be a collection in the function (see below).

- If the function cannot fail and is in no circle of tail calls, `R` is the C type of its result.
- Else `R` is a struct of its result `v` and a word `e`: 0 if there is a result, the error if there is
  none, or `EM_JUMP` (1).

A function value has a C function of the type `RWord (*)(Word *sp, Word self, Word a, ..)`: it gets itself
first, and all is words. Where a function of the program is used as a value, a small C function in
between converts the arguments and the result.

### An example

```
fn total(xs: List[Int], by: Int) -> List[Int] {
  xs match {
    []          -> []
    [x, ..more] -> [x * by + LIMIT, ..total(more, by)]
  }
}
```

```c
static Word f10_Main_total(Word *sp, Word w0, uint32_t i3) {
  Word w6, w8, w10;
  uint32_t i5;
  if (EM_UNLIKELY(em_due)) {
    sp[0] = w0;
    em_collect(sp + 1);
  }
  if (w0 == EM_SMALL(0)) {
    return EM_SMALL(0);
  }
  i5 = (uint32_t)em_field(w0, 0);
  w6 = em_field(w0, 1);
  w8 = em_consts[1].value;
  if (EM_UNLIKELY(em_consts[1].state != 2)) {
    sp[0] = w6;
    w8 = em_const(sp + 1, 1);
  }
  sp[0] = w8;
  w10 = f10_Main_total(sp + 1, w6, i3);
  return em_make2(EM_HEAD(1, 2), em_small(i5 * i3 + (uint32_t)w8), w10);
}
```

### The names in the file

The first letter tells what it is. The number makes the name unique, and the rest of it is for people who
read the file or a profile.

| Name | |
| --- | --- |
| `f1_name` | a function of the program |
| `c1_name` | the function of a closure |
| `v1_name` | `f1_name` as a function value: gets and gives words |
| `k1_name` | gives the value of a const |
| `j1_name`, `a1` | make a last call that was left to somebody else: of `f1_name`, or of a function value with one argument |
| `o1`, `t1` | an object and a text that never change |
| `p1` | the type of function values with one parameter |
| `w2`, `i3`, `l3`, `d3` | variables: a word, a number of 32 or 64 bits, a `double`. Words have even numbers |
| `rw`, `ri`, `rl`, `rd` | the result of the last call, with its error |
| `L4`, `g5` | a place to jump to, a guard |

### Errors and defects

An error (`fail`) comes back as `e`. The caller looks at it and goes on to the handler or returns.

A defect (`panic`, a division by zero, ..) is `em_panic`, which never comes back: it jumps (`_longjmp`) to
the innermost place in the program that catches defects (`Exit.attempt`, a test, or the evaluation of a
const), or ends the program with `defect: MESSAGE` on stderr and exit code 101. The code for a program
without a defect does nothing for this. Nothing catches `out of memory`, which always ends the program.

```c
struct EmGuard g3;
em_open(&g3);
if (_setjmp(g3.at) == 0) {
  /* the body */
  em_close(&g3);
} else {
  /* the handler, with the message in `em_what` */
}
```

`em_close` is on every way out of the body: also where an error leaves it, or a turn of a loop outside.
`em_panic` closes the guard before it jumps. A local of C that a handler uses was set before `_setjmp` and
is not changed afterwards.

### Tail calls

- A tail call of the function itself is a `goto`.
- One that leads on and never comes back in a circle is a usual call.
- That of a function value can lead to every function that is used as a value and to every closure. So these
  are in circles too.
- In a circle, `em_turns` counts such calls down. Most of them are usual calls. When there are no turns
  left, the function puts the arguments into `em_words`, `em_longs` and `em_reals`, and a C function that
  makes the call into `em_next_call`, and returns `EM_JUMP`. Whoever called the first function of the
  circle in another place than the last one makes the call then, with `EM_TURNS` new turns, and again as
  long as `EM_JUMP` comes back.
- After that `em_turns` is 0. So a circle inside of a turn of another one does not give new turns to the
  outer one, which then leaves its next call to its own caller, and each of them has at most `EM_TURNS`
  calls on the stack. When a guard catches a defect, it puts back what `em_turns` was when it was opened.
- Who calls such a function from outside always has to do this: another function, a handler, and also
  `k1_name`, `v1_name` and `em_main`. The macro for it is `EM_CIRCLE`.

Recursion in another place than the last one uses the stack of C. The program runs on a stack of 1 GiB,
of which only what is touched takes memory. A recursion that goes through a circle in each of its steps can
have `EM_TURNS` calls on the stack for each of them, unless the C compiler makes jumps of these calls. Such
a recursion cannot go as deep as others.

## Memory

Objects are never moved. The collector marks what can be reached and makes lists of the holes. It is
exact: it knows all words that are still needed, and nothing else keeps an object alive.

### The stack of words

A C compiler does not tell where the locals of a function are. So there is a second stack, of words. A
function that is called with `sp` may use the words from `sp[0]` on. Everything below `sp` belongs to the
functions that are waiting for it.

Before a call in which there can be a collection, the function writes the words that it still needs after
the call to `sp[0] .. sp[k - 1]`, unless they are there already, and calls with `sp + k`. A slot below `sp + k`
with a word that is not needed any more is set to 0, and so is one of which the function does not know
what is in it: after ways with different words come together, or because a call since then began below it.
The arguments of the call are the business of the called function. Because no object moves, nothing is
read back.

### Where collections begin

Only in the routines of the runtime that get an `sp`, and in polls: `if (em_due) em_collect(sp + k);`.
`CollectFacts` puts polls into loops and functions so that there is only a limited number of small
objects between two of them. Objects that are only made on the way to a failure count as well, if the
program can come by there again after it. But a loop does not poll for them if the failure ends the loop.

If functions that call each other in a circle make small objects on the way around, one of them polls when
it begins. It is the same for one that calls itself. What they make after the call has come back stays at
least until the next poll, and the next one can be after the end of the whole recursion. That is not more
than the stack of C has room for.

`em_new` gives memory for a small object and never collects. If there is no room in the current run of
free words, it takes the next hole, or new memory from the system, and all of that run counts as taken. It
sets `em_due` at the latest when twice as much was taken since the last collection as was alive after it, and
64 MiB more. That is also when the targets with machine code collect. But new memory is slow, because the
system has to clear it, and it is in no cache. So `em_due` is set sooner if a collection has little to look
at: after 1 MiB, and 64 words more for each word that is alive, each word on the stack, and each const. The
collector also goes through a map of the heap up to the last object. For every four words there it is one
word more.

The heap is one range of addresses. The program first asks for twice the memory of the machine, and at least
for 64 GiB. It asks for 1 TiB if the system does not tell how much memory there is, and for `N` bytes with
`-DEM_HEAP_LIMIT=N`. When the system refuses, or an address would need more than 48 bits, it asks for the next
smaller power of two, and so on. None of the two stacks is larger than half of what it gets. On macOS a large
range takes time, when the program starts and when it ends: 1.5 ms in all for 1 TiB, and 0.1 s for 64 TiB. The
system gives the memory itself only when the heap gets there. When it refuses that, the heap does with what it
has. It asks again when it gets near the end of that, after each collection, and if an object has no place
without more.

The first use of each page costs a fault. So on Linux the heap asks with `madvise` for huge pages, which mostly
have 2 MiB, where the others mostly have 4 KiB. They begin 256 KiB after the start of the heap, so that a small
program does not pay for one. The kernel decides whether it gives them.

An object of more than 32 KiB gets a run that is up to 4 KiB longer, and can begin a bit after its start, so
that its offset within 4 KiB is another one than that of the object before it. Otherwise all arrays whose size
is a power of two would have nearly the same one. A loop that reads one of them and writes another is slow
then: the processor first compares only the lower 12 bits of the addresses, so a load seems to need what was
just stored, and waits. In a hole that is hardly longer than the object there is less room for that, or none.

All this is only so if nobody limits the memory of the program: the heap has addresses for 64 GiB, and `ulimit -d`
does not allow less than that. Where there is a limit, the program may need all of it. Then the heap asks for no
huge pages, there is no room between the objects, and `em_due` waits for the 64 MiB and twice what is alive. An
object stays where it is, so what an early collection keeps could be in the way of a large one. If the system
refuses more and did not tell of a limit, this is so from then on. Objects that got room before keep it, and the
one for which it refused can have some too.

Where there is little room, `em_due` is set sooner: when half of the room is taken that there was after the
last collection. All of that may be in holes that are too small for the next object. So half of the largest
part that is free is kept for the end, be it a hole or what is behind the last object, and `em_due` is set as
well when less is left of it. Runs are shorter then, so that there are several in it. If there is no room for
an object even so, the program ends with `defect: out of memory`.

There is a list for each size of holes from 2 to 15 words, and one for each power of two from there on. A
single free word is not used. A small hole has room for an object or two. So the others go first, those of the
smallest sizes before larger ones. A collection puts the holes of a list into the order of their addresses,
and what is left of a hole goes to the front. In the first list that can have one for an object some are too
short for it. Only 16 are tried there, then come the other lists, and then the room behind the last object.

If that is not enough, or if it is the largest part and less than half of it would be left, the first of
these lists becomes a tree before the search. If the system does not give what should be there, this is done
after it, and there is a second search. The tree is ordered by the bits of the sizes and stays until the next
collection. The smallest hole that is long enough is on one of two ways through it, and no way is longer than
a size has bits. So larger ones are there for larger objects.

An object that the collector finds waits in a ring before its fields are looked at. So the memory of
several objects is fetched at the same time.

So an object can be filled word by word after `em_new`, and its address can be in a local that the
collector does not know, as long as there is no call that gets an `sp`. All fields of an object are
evaluated before `em_new`, and the last one is stored before the next such call. This holds in the runtime
too: a routine that makes more than one object, as `em_read_chunks` does, has those that it has made so
far in `sp[..]` when it collects, or hands them to the collector together with its arguments.

With `-DEM_GC_STRESS` there is a collection at every place where there can be one, and free memory is
filled with a pattern. That is for tests. Large programs would take too long: `-DEM_GC_STRESS=99` only
collects at each of the first 99 of these places, and then at every 99th.

## Consts

`em_consts[i]` has the value of a const, its state, and the function that evaluates it. The code looks at
the state itself and only calls `em_const(sp + k, i)` if the value is not there yet.

| State | |
| --- | --- |
| 0 | not evaluated yet |
| 1 | being evaluated. To need it now is the defect `const X refers to itself while being evaluated` |
| 2 | `value` is the value |
| 3 | `value` is the message of the defect that ended the evaluation: `while evaluating const X: ..`. Every use raises it again |

A const that needs itself goes back to state 0, because whether it does depends on where the evaluation
began.

## Meaning of the operations

The same as for every other target:

- `Int` and `UInt` have 32 bits, `Int64` and `UInt64` 64, `UInt8` 8. All wrap around. The least number
  divided by -1 is itself, and the rest is 0.
- A division by 0 is the defect `division by zero`.
- A shift by a negative number is the defect `negative shift amount: N`. From the width of the type on, all
  bits are shifted out: the result is 0, or -1 for a negative number that is shifted right with its
  sign.
- Texts are compared by their bytes, objects field by field, first by their tags. A NaN is equal to a NaN
  and greater than all other numbers there. `==` and `<` of two `Float`s are those of IEEE 754.
- An array has at most 268435454 elements and a text at most 2147483639 bytes. What is longer is the defect
  `out of memory`. A text like `"#{a}#{b}"` that is not used at all is not made, and then it is not too long
  either.

## The contract between `CCodegen` and `CRuntime`

The file is: a first line that says who made it, `#define EM_CONSTS n`, `#define EM_ARGS n` (at least 1),
`CRuntime.text()`, and then what is made for the program. Every name of the runtime begins with `em_`,
`EM_` or `Em`, or is `Word`, `RWord`, `RSmall`, `RReal` or `RLong`.

The program gives:

```c
static struct EmConst em_consts[EM_CONSTS + 1];   /* with its values, one more than there are */
static int em_main(Word *sp);                     /* runs the program, gives its exit code */
```

The runtime gives the types

```c
typedef uint64_t Word;
typedef struct { Word v; Word e; } RWord;
typedef struct { uint32_t v; Word e; } RSmall;
typedef struct { double v; Word e; } RReal;
typedef struct { uint64_t v; Word e; } RLong;
struct EmGuard { struct EmGuard *before; int32_t turns; jmp_buf at; };
struct EmConst { Word value; Word name; Word (*make)(Word *sp); uint32_t state; };
```

these that are inline or macros, and except for `EM_CIRCLE` never collect

```c
EM_HEAD(tag, size)              /* the head of an object, for `static const` too */
EM_FIXED(tag, size)             /* the same with the mark: of an object that never changes */
EM_SMALL(n)                     /* the word of a small number, for `static const` too */
EM_TEXT(name, "..")             /* makes a `static const` text */
EM_LIKELY(x) EM_UNLIKELY(x)
EM_JUMP                         /* 1 */
EM_TURNS                        /* some hundred */
EM_CIRCLE(r, R, call, sp)       /* `r = call;` from outside of a circle. R is the type of `r`. This can
                                   collect if a function in the circle can */
EM_LATER(f)                     /* makes `f` the `em_next_call` */
Word em_small(uint32_t)         uint32_t: a cast of the word
Word em_of_real(double)         double em_real(Word)
Word em_int64(uint64_t)         Word em_uint64(uint64_t)          /* make an object */
uint64_t em_long(Word)                                            /* of both of these */
uint64_t em_bits(double)        double em_from_bits(uint64_t)     /* em_bits of any NaN is one number */
int em_is_object(Word)          /* for a word that is no Float */
uint32_t em_tag(Word)           /* of an object: the lower 16 bits, so without the mark */
uint32_t em_size(Word)          /* of an object */
Word em_field(Word, i)          /* of an object, from 0. Also the element of an array */
uint32_t em_byte(Word, uint32_t i)
int em_marked(Word)             /* of an object */
Word *em_new(size_t words)      /* memory for the head and the fields, not cleared */
Word em_make2(Word head, Word, Word)            /* an object with two fields. Also em_make1, 3 and 4 */
void em_put(Word a, uint32_t i, Word x)         /* writes an element of an array that is not shared */
Word em_share_if(Word a, Word x)                /* `x`, with the mark if `a` has it */
Word em_quiet_const(uint32_t i)                 /* of a const that can neither collect nor fail */
uint32_t em_div(uint32_t, uint32_t) em_rem(..)  /* with a sign. em_udiv, em_urem: without one */
uint32_t em_shl(uint32_t, uint32_t by)          /* em_shr: with the sign, em_ushr: with zeros */
uint64_t em_div64(uint64_t, uint64_t) em_shl64(uint64_t, uint32_t by)  /* and so on */
double em_float_min(double, double) em_float_max(double, double)  /* a NaN is greater than all numbers */
uint32_t em_order(uint32_t, uint32_t)           /* 0, 1 or 2, of two UInts. Also em_order_int, _long, _ulong */
void em_open(struct EmGuard *)  /* sets `before` and `turns` and makes it `em_guard` */
void em_close(struct EmGuard *) /* makes `before` the `em_guard` again */
```

these that are functions and never collect

```c
Word em_share(Word)             /* sets the mark of a constructor or array that has none, gives the word */
int32_t em_compare(Word, Word)  /* -1, 0 or 1, of two values of one type */
uint32_t em_same_text(Word, Word)
uint32_t em_array_same(Word, Word)            /* the same size and the same words */
uint32_t em_array_scan(Word a, Word x)        /* the index of the first element that is this word, or -1 */
uint32_t em_dense_sum32(Word a, uint32_t)     /* also and32, or32, xor32: with a start value */
Word em_dense_copy_words(Word a, Word to)     /* also inc32, not_bool: gives `to`, of the same size */
void em_write(uint32_t fd, Word text)
uint32_t em_arg_count(void)
uint32_t em_is_linux(void) em_exists(Word path) em_is_dir(Word) em_mkdir(Word) em_remove(Word)
uint32_t em_write_file(Word path, Word data, uint32_t mode)
_Noreturn void em_panic(Word message)
_Noreturn void em_panic_zero(void)            /* division by zero */
_Noreturn void em_panic_shift(uint32_t by)    /* negative shift amount: -1 */
_Noreturn void em_exit(uint32_t code)
uint32_t em_run(Word args)      /* `Std.Process.run_program` */
```

and these that can collect. They keep their own arguments alive.

```c
void em_collect(Word *sp)
Word em_const(Word *sp, uint32_t i)
Word em_join(Word *sp, uint32_t n, const Word *texts)
Word em_concat(Word *sp, Word list)                    /* of texts */
Word em_slice(Word *sp, Word text, uint32_t from, uint32_t to)
Word em_of_bytes(Word *sp, Word list) em_of_words_rev(Word *sp, Word list) em_of_chunks(Word *sp, Word lists)
Word em_array_from_list(Word *sp, Word list) em_array_fill(Word *sp, Word value, uint32_t n)
Word em_array_zero(Word *sp, uint32_t n) em_array_copy(Word *sp, Word a)
Word em_array_slice(Word *sp, Word a, uint32_t from, uint32_t to) em_array_append(Word *sp, Word a, Word b)
Word em_arg_at(Word *sp, uint32_t i) em_program_path(Word *sp) em_own_path(Word *sp)
Word em_read_chunks(Word *sp, Word path) em_read_dir_chunks(Word *sp, Word path)
```

and the variables `em_due`, `em_guard` (the innermost `struct EmGuard`), `em_what` (the message of the
last defect, which who catches it reads first, since no collection keeps it), `em_turns`,
`em_words[EM_ARGS]`, `em_longs[EM_ARGS]`, `em_reals[EM_ARGS]` and `RWord (*em_next_call)(Word *sp)`, which
stands for a function of any of the four kinds of results and is converted to the type that it has before
it is called.
