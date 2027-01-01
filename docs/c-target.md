# The `c` target

`emelac build . --target c` writes the whole program as one C11 file and has the C compiler of the
system make the executable file from it. `--target native` stays what it is: the machine code that
`emelac` writes itself. The two have nothing in common behind the optimizer.

```
emelac build .        --target c              target/emela/c/main.c and target/emela/c/main
emelac test .         --target c -o tests     tests.c and tests
emelac build app.emel --target c -o app.c     app.c only, for a C compiler somewhere else
```

## The C compiler

- `EMELA_CC` is the name or path of the C compiler, as it is for the official compiler. It is one name,
  without options. If it is empty or not set, the first of `cc`, `clang` and `gcc` in `PATH` is used.
- `EMELA_CC_ARGS` has more options, separated by white space. They come last.
- The command is `CC -std=c11 -O2 -ffp-contract=off -o OUT OUT.c -pthread -lm $EMELA_CC_ARGS`.
- If there is no C compiler, or it fails, the C file stays, and `emelac` says where it is and ends with
  exit code 1.
- A `.c` file at the place of the output that `emelac` has not made is not written over.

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
| `CBody` | expressions and statements |
| `CMatch` | patterns |
| `CPrims` | operators and intrinsic functions |
| `CCode` | pieces of C: expressions that know how tight they bind, numbers, texts, names |
| `CFrame` | which words a function shows to the collector |
| `CRuntime` | the C code that every program has |

It shares `ValueKinds` (which values can be numbers of the machine), `CollectFacts` (which calls can
collect) and `TailCalls` (which tail calls go in circles) with other targets. These look at the program
only.

### The C11 output of IR v2

`Ir2C11Exit` with `Ir2C11Outline`, and `Ir2GeneralC11`, print single functions of IR v2 and use
`runtime/emela_*.h`. They are there to try out the lowering of IR v2. They are no target, they are not
part of the compiler's executable file, and nothing of them is used by `--target c`, nor the other way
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
be a collection in the function (see below). The number makes the name unique, the rest of it is for
people who read the file or a profile.

- If the function cannot fail and is in no circle of tail calls, `R` is the C type of its result.
- Else `R` is a struct of its result `v` and a word `e`: 0 if there is a result, the error if there is
  none, or `EM_JUMP` (1).

A function value has a C function of the type `RWord (*)(Word *sp, Word self, Word a, ..)`: it gets itself
first, and all is words. Where a function of the program is used as a value, a small C function in
between converts the arguments and the result.

### Errors and defects

An error (`fail`) comes back as `e`. The caller looks at it and goes on to the handler or returns.

A defect (`panic`, a division by zero, ..) is `em_panic`, which never comes back: it jumps (`_longjmp`) to
the innermost place in the program that catches defects (`Exit.attempt`, a test, or the evaluation of a
const), or ends the program with `defect: MESSAGE` on stderr and exit code 101. The code for a program
without a defect does nothing for this.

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
- In a circle, `em_turns` counts such calls down. Most of them are usual calls. When there are no turns
  left, the function puts the arguments into `em_words`, `em_longs` and `em_reals`, and a C function that
  makes the call into `em_next_call`, and returns `EM_JUMP`. Whoever called the first function of the
  circle in another place than the last one makes the call then, with `EM_TURNS` new turns, and again as
  long as `EM_JUMP` comes back.
- That caller also puts `em_turns` back to what it was before its call. So a circle inside of a turn of
  another one does not give new turns to the outer one, and each of them has at most `EM_TURNS` calls on
  the stack. A guard puts it back as well.

Recursion in another place than the last one uses the stack of C. The program runs on a stack of 1 GiB,
of which only what is touched takes memory.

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
objects between two of them.

`em_new` gives memory for a small object and never collects. If there is no room in the current run of
free words, it takes the next hole, or new memory from the system. It sets `em_due` when twice as much was
taken since the last collection as was alive after it, and 64 MiB more. The native targets collect as
often.

Wide holes are taken first, in the order of their addresses. A hole of less than 16 words has room for an
object or two, so these are used last. An object that the collector finds waits in a ring before its
fields are looked at. So the memory of several objects is fetched at the same time.

So an object can be filled word by word after `em_new`, and its address can be in a local that the
collector does not know, as long as there is no call that gets an `sp`. All fields of an object are
evaluated before `em_new`, and the last one is stored before the next such call. This holds in the runtime
too: a routine that makes more than one object, as `em_read_chunks` does, has those that it has made so
far in `sp[..]` when it collects.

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
  `out of memory`.

## The contract between `CCodegen` and `CRuntime`

The file is: a first line that says who made it, `#define EM_CONSTS n`, `#define EM_ARGS n` (at least 1),
`CRuntime.text()`, and then what is made for the program. Every name of the runtime begins with `em_`, `EM_`, `Em`, or is `Word`, `RWord`,
`RSmall`, `RReal` or `RLong`. The names of the program begin with another letter and a digit follows.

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

these that are inline or macros, and never collect

```c
EM_HEAD(tag, size)              /* the head of an object, for `static const` too */
EM_SMALL(n)                     /* the word of a small number, for `static const` too */
EM_LIKELY(x) EM_UNLIKELY(x)
EM_JUMP                         /* 1 */
EM_TURNS                        /* some hundred */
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
double em_float_min(double, double) em_float_max(double, double)  /* a NaN is greater than all numbers */
uint32_t em_order(uint32_t, uint32_t)                             /* 0, 1 or 2, of two UInts */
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
Word em_arg_at(Word *sp, uint32_t i) em_program_path(Word *sp)
Word em_read_chunks(Word *sp, Word path) em_read_dir_chunks(Word *sp, Word path)
```

and the variables `em_due`, `em_guard` (the innermost `struct EmGuard`), `em_what` (the message of the
last defect), `em_turns`, `em_words[EM_ARGS]`, `em_longs[EM_ARGS]`, `em_reals[EM_ARGS]` and
`RWord (*em_next_call)(Word *sp)`, which stands for a function of any of the four kinds of results and is
converted to the type that it has before it is called.
