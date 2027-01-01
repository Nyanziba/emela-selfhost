# Benchmarks

Algorithms for robots, images, machine learning and everyday programs, written in Emela the way a
user would write them. They measure how fast the programs are that this compiler makes, and they
check that every target gives the same result to the last digit. `bench/run` builds them with
several compilers, runs them one at a time, and compares the outputs, the times and the memory.

```sh
bench/deps              # once: gets the libraries that the benchmarks use
bench/run --list        # the areas, with what is in them
bench/run --list sort   # the benchmarks of an area with their small and full sizes
```

## Results so far

Interim results of 2027-01-01, with the time of the programs of the official compiler 0.30.0 as 1. Less is
faster.

| | macOS, Apple M4 | Linux, Xeon 8581C |
| --- | ---: | ---: |
| by way of C (`native`) | 0.99 | 1.10 |
| machine code of this compiler (`machine`) | 1.18 | 1.52 |

[results/2027-01-01.md](results/2027-01-01.md) has the areas, the memory, the times to build, and how this
was measured. The files next to it have every benchmark.

## Running

```sh
bench/run                                           # everything, as machine code, js and wasm (this takes hours)
bench/run --targets machine linalg sort:heap        # one area, and one benchmark of another
bench/run --targets native --compilers official,now # both by way of C, with the same C compiler
bench/run --size small compute                      # a quick look: small sizes, so hardly any times
bench/run --json now.jsonl image vision             # also one line of JSON for each result
bench/run --table a.jsonl b.jsonl                   # one report from several such files
```

It needs Python 3.8, Node.js for `js` and [Wasmtime](https://wasmtime.dev) for `wasm`. The report is
Markdown on the standard output, the progress is on the error output.

These compilers are compared, unless `--compilers` says otherwise:

| Name | Compiler |
| --- | --- |
| `official` | `emela` from the `PATH` or `~/.emela/bin`. Its programs for this machine go through the C compiler, also where the others make machine code. What they print is right for all others. |
| `before` | this compiler before it had an optimizer: a fixed commit with `before.patch`, which only makes it read the programs of today. The clone needs that commit, so a shallow one is not enough. |
| `now` | the compiler of this checkout as it is, built from the seed and then by itself, or `--now FILE`. |

`--compilers official,now,path/to/emelac` takes other compilers by their files. A compiler uses the
`lib` next to it if there is one, and that of the checkout otherwise. What is built stays in
`build/bench`, and is built again only if a source, the library or the compiler is another one.

### On another machine

The archive has the programs, their right outputs and the script. The other machine needs only
Python, and `node` or `wasmtime` if programs for them are to run. A script that is not in the
archive takes it with `--from FOLDER`.

```sh
bench/run --pack bench.tgz --targets machine,js    # here
tar xzf bench.tgz && emela-bench/run --limit 20    # there
```

This compiler builds for every machine (`--targets linux-x86_64`), but the official one only for the
machine that it runs on. To have its times too, pack on a machine of the same kind.

### Against Ruby

`compute` and `structures` have the programs of the table of
[Spinel](https://github.com/matz/spinel), a compiler for Ruby. `--ruby FOLDER` times the originals,
from the folder `benchmark` of its sources, with the installed Ruby (2.7 or later), and the programs
in machine code at the same sizes. This comes after the other tables, which `--size small` keeps short:

```sh
bench/run --targets machine --size small --ruby spinel/benchmark compute structures
```

## Reading the result

- **Problems** come first: a program that prints something else than that of the official compiler
  for this machine, that fails, or that a compiler refuses. They make the exit code 1. Without the
  official compiler the outputs are compared with the stored ones, which are of the small sizes.
  Every Emela run must also print at least one `right: True`, and every check must pass. Even
  identical wrong answers fail. `--write-expected` keeps the previous file if a check fails.
- A **time** is the user time of the process, the least of five runs after one that does not count
  (two runs if they take more than `--enough` seconds together). The programs of the compilers take
  turns, so that a change of the machine meets all of them. The start of the process is part of it:
  a few hundredths of a second for `node`, and less than one for the others.
- `> 10` went over the limit (`--limit`) and was ended. The number is smaller if a busy machine gave
  the program less than that in six times the limit. `< 0.01` is too short to measure.
- `before/now` is how many times as long the program of `before` takes: 2.00 means that `now` is
  twice as fast. `official/now` below 1 means that the official compiler makes the faster program.
- The **geometric mean** is over the benchmarks where both times are numbers. Behind it is how many
  these are. Programs over the limit are left out, so with many of them it says too little: the
  column `over the limit` has their number.
- **MB** is the largest amount of memory that the process had. On Linux this cannot be less than
  what the script itself uses, and is then given as `< 27.0`.
- The report has the machine, the versions, and its load before and after. If it says that the
  machine was busy, the times are good for nothing but a first look.

## Results that are stored

`expected.txt` of an area is what its benchmarks print at their small sizes with the official
compiler. With it a change of this compiler can be checked without the official one, in a few
minutes:

```sh
bench/run --check                    # all areas as machine code, js and wasm, no times
bench/run --write-expected sort      # after a change of a benchmark, needs the official compiler
```

## Adding a benchmark

An area is a folder with `Pome.toml`, `src/main.emel` and one module for each topic in `src`, with
tests in `test`. `common` has what they share: random numbers, flat arrays, trees, the command line.
Start a new area as a copy of the `Pome.toml` of another one. `bench/run` finds it by itself, and
the first sentence of the comment at the top of `main.emel` is what `--list` says about it.

1. Write the algorithm as a `pub fn` that prints nothing, and test it. Name its source.
2. Write a `pub fn name(size: Int) -> List[String]` that makes its input from the size, always the
   same (`Common.Rng`), runs the algorithm, and gives a few short lines. Making and checking the
   input should take a small part of the time.
3. Print `right: True` for each passing check and `right: False` for a failure. Compare against a
   known answer, a property that must hold, or a slower method. Include a sum, an error or a hash
   to pin the result to the last digit across targets.
4. Add `Bench("name", small, size, Topic.name)` to the list in `main.emel`. `size` takes 0.2 to 1
   second as the program of the official compiler. `small` takes a few milliseconds, also where `Array.set`
   copies the whole array. For a short training run, check a deterministic intermediate result.
   Keep the convergence check at full size.
5. `bench/run --write-expected AREA`, and `bench/run AREA:name` to see the times.

## Where the ideas come from

The programs of `compute` and `structures` are written after the benchmarks of
[matz/spinel](https://github.com/matz/spinel) at commit d011944718aa6234a92604385c645eb5865c844f
(MIT licence), which has many of them from the Computer Language Benchmarks Game, yjit-bench and
others. The Ruby sources are not here. The other algorithms name their authors and years in the
comments of their modules.
