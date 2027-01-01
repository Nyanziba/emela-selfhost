# The `machine` target

`emelac build . --target machine` writes the executable file for this computer, and next to it its
assembly: the same instructions and constants as text. `emelac` writes both itself, without an assembler.

```sh
emelac build .        --target machine                  # target/emela/machine/main.s and target/emela/machine/main
emelac test .         --target machine -o checks        # checks.s and checks
emelac build app.emel --target machine -o app.s         # app.s only
emelac build app.emel --target linux-x86_64 -o app.s    # app.s only, for another system
```

The program is the same file as for this system by its name, such as `--target macos-arm64`. If there is a
`NAME.s` that `emelac` has not made, or a link with this name, it stays, and that is an error. The files that
it has made begin with a line that says so, and an empty one counts as one of them.

## The program from its assembly

The first line of the file has the command for it. Clang, and GCC with the assembler of GNU from version 2.38
on, take the text without a message.

```sh
cc FILE.s -o NAME                                              # macOS
cc -nostdlib -static -Wl,-Ttext=0x100001000 FILE.s -o NAME     # Linux
```

On Linux the address is needed: the runtime takes a word below 4 GiB for a number, so nothing of the program
can be there. Linkers for macOS begin above it anyway. This option is the one that means the same to the
linkers of GNU and LLVM, but it is only for the code, and some of them put read-only data before that. So the
constants are in `.text` too.

On Linux arm64 the instructions and constants have the same bytes as in the file that `emelac` writes, before
any changes that the linker makes to the instructions. On macOS the linker can put the objects at another
distance from the code. On x86-64 there is more than one encoding for many instructions, and assemblers
choose others, so that the addresses differ.

## The text

It starts with the functions, in the order that they have in the program, and ends with the constants.

| | macOS | Linux |
| --- | --- | --- |
| where the program starts | `_main` | `_start` |
| the function `Main.main` | `_Main.main` | `Main.main` |
| a place in the function number 3, which is for jumps only | `L3_12` | `.L3_12` |
| a constant | `l_text_1` | `.Ltext_1` |

The functions have the names that they have in the compiler. Those without a module are of the runtime, such
as `allocate`. A name with other characters than letters, digits, `_` and `.` is in quotes, such as
`"$thunk$Main.main"`. So is one that can look like a number or a register, such as `"3dMath.add"` or `"V1.get"`.

| Constant | What it is |
| --- | --- |
| `text_N` | the object of a text: the tag -1, the number of bytes, and the bytes up to a multiple of 8 |
| `int64_N` | the object of an `Int64` or a `UInt64`: the tag -3 or -4, the size, and the number |
| `object_N` | a fixed object, such as a list, a record or an array, also a function without captures on arm64 |
| `float_N` | a `Float`, which is also there in decimal (x86-64) |
| `function_N` | the object of a function that has captured nothing (x86-64) |
| `.Lsign` | the bit for the sign of a `Float` (x86-64) |

For arm64 the instructions are written as LLVM shows them. A few that clang refuses, such as one that loads a
register twice, are there as `.inst`. For x86-64 they have the syntax of Intel. `.Lmemory` is the memory of the
runtime, 1 GiB after the code. Every `call collect_live` has a `.short` after it, which the collector reads: it
says which registers have values.

## Objects in the program file

When all fields of an object are known, the code gets its address with `adrp` and `add` on arm64 or `lea` on
x86-64. In `[x, 2, 3]` the tail `[2, 3]` is in the file and the code makes only the first cell. A const with such a
value needs no initializer, and neither does one with an array of a list that is known, unless the list ends
with another const: many lists can, and each array would have all items of that one again. The header has the
shared mark, so the object is never written. The collector passes over it, as it does over a text. A change
to a literal array makes a copy. On arm64 the last object has three spare words after it because the routine
that copies arrays reads four words at a time. On x86-64 it reads exactly as many words as the array has.

A number that the compiler knows is not read from the file: with `const SIZES = Sizes(10, [1, 2])`, the code
has the number 10 for the first field, and for the size of a known array its number of elements.

The same object is there once, also when several functions have it. Only a const has a place of its own, and
so has the array of its items, which is there once for all who make one. What is in an object comes right
after it, as its own copy, except for consts and for what a local stands for if that has more than four
words, or a text or a name of more than 100 bytes: the object has the address of those. On x86-64 a function
has one place too, whether the code uses it or an object.

The objects follow the texts and the 64-bit numbers. Each starts at a multiple of 8 bytes. An address in
one is a `.quad` with the name of a text, a number, a function or another object. An object inside one
has an offset from its start, as in `.quad l_object_3 + 24`.

On Linux the objects stay in `.text` and the addresses are final. On macOS the assembly puts them in
`__DATA,__const`. In the executable that `emelac` writes they have a segment of their own,
`__DATA_CONST`, after `__TEXT`. The loader moves the addresses listed in `__LINKEDIT` with the program
and then makes the segment read-only.

## What it is made from

`Assembly` prints the functions that `Assembler` and `X64Assembler` encode. The machine code itself is there
before, so `AarchText` and `Amd64Text` read it back: the text cannot say something else than the program does.
An instruction that they do not know is a defect of the compiler, not a hole in the text.

`bin/machine-conformance` makes every program of `tests/programs` a second time from its assembly, and compares
what the two write.
