# emela-selfhost

An Emela compiler written in Emela. It compiles a subset of the language (`docs/subset.md`), in
which it is written itself, directly from `Pome.toml` projects or `.emel` files to standalone
native executables:

| Target | File |
| --- | --- |
| `macos-arm64` (default on macOS) | Mach-O (AArch64) with an ad-hoc signature |
| `linux-arm64` (default on Linux ARM64) | static ELF64 (AArch64), for kernels with pages of 4, 16 or 64 KiB |
| `linux-x86_64` (default on Linux x86_64) | static ELF64 (x86_64) |

It reads source files, resolves `Pome.toml` manifests and local `[dependencies]`, emits AArch64 or
x86_64 machine code, writes the Mach-O/ELF64 executable directly via native OS syscalls, and signs
Mach-O binaries itself: no C compiler, assembler, linker, LLVM, `codesign`, `xxd`, or Rust
toolchain is required. The output bytes depend only on the sources and target, not on the host OS
or architecture.

## Usage

    ./build/stage2 build                                             # build current Pome.toml project
    ./build/stage2 build . -o build/stage3                           # self-host to explicit output
    ./build/stage2 build . --target linux-arm64 -o build/stage2-linux-arm64
    ./build/stage2 build . --target linux-x86_64 -o build/stage2-linux-x86_64
    ./build/stage2 build tests/programs/hello.emel -o hello && ./hello
    ./build/stage2 test . -o build/selftest && ./build/selftest

Options:
- `build [INPUT]` / `test [INPUT]`: `INPUT` defaults to `.` (accepts a project directory, a
  `Pome.toml` path, or a single `.emel` file).
- `--target NAME`: `macos-arm64`, `linux-arm64`, or `linux-x86_64` (overrides `[build].target` in
  `Pome.toml` and defaults to the host OS and architecture).
- `-o FILE` / `--out-dir DIR`: output executable path (default for projects:
  `<project>/target/emela/<target>/main`; for single files: `main`).
- `--lib DIR`: explicit standard library directory (otherwise auto-discovered from `<project>/lib`,
  `<exe_dir>/../lib`, `<exe_dir>/lib`, or `./lib`).
- `--hex`: legacy hex-on-stdout mode for Stage-0 / `bin/emelac` compatibility.

## Bootstrap & Verification

    bin/bootstrap --selfhost build/stage2    # pure self-hosted bootstrap on macOS and Linux (Docker)
    bin/conformance --linux build/stage2-linux-arm64 build/stage2
                                             # conformance suite on macOS and Linux

| File in `build/` | Made by | On |
| --- | --- | --- |
| `stage2` | seed compiler | macOS ARM64 |
| `stage3` | `stage2` | macOS ARM64 |
| `stage2-linux-arm64` | `stage2` | macOS ARM64 |
| `stage2-linux-x86_64` | `stage2` | macOS ARM64 |
| `stage3-linux-arm64` | `stage2-linux-arm64` | Linux ARM64 |
| `stage3-linux-x86_64-from-arm64` | `stage2-linux-arm64` | Linux ARM64 |
| `stage3-macos-from-linux` | `stage2-linux-arm64` | Linux ARM64 |

All three targets reach a cross-hosted fixed point: `macos-arm64`, `linux-arm64`, and
`linux-x86_64` compilers produce bit-identical binaries for every target regardless of whether the
compiler itself runs on macOS ARM64, Linux ARM64, or Linux x86_64.

The checks on Linux ARM64 run in Docker (`bin/linux`). `bin/bootstrap --macos-only`, and
`bin/conformance` without `--linux`, leave them out.

## Direct File I/O & `Pome.toml`

The runtime implements native macOS ARM64, Linux ARM64, and Linux x86_64 file system syscalls
(`open`/`openat`, `read`, `write`, `close`, `unlink`/`unlinkat`, `mkdir`/`mkdirat`,
`access`/`faccessat`, `getdirentries64`/`getdents64`) exposed through `Std.Fs`
(`lib/std/fs.emel`), removing the old `bin/emelac` / `xxd` / 1 MiB argv limitation.

`Pome` (`src/pome.emel`) parses `Pome.toml` manifests (`[pome]`, `[build]`, and local path
`[dependencies]`), recursively discovers `src/**/*.emel` and `lib/**/*.emel`, and maps relative
file paths to Emela module names.

## Source

`Lexer`, `Parser` (to `Syntax`), `Scope` (names), `Check`, `Infer` and `Coverage` (to `Core`),
AArch64 backend (`Codegen`, `Aarch`, `Runtime`, `AsmText`, `Assembler`), x86_64 backend
(`X64Codegen`, `Amd64`, `X64Runtime`, `X64Assembler`), `Macho` with `Digest` (the Mach-O file and
ad-hoc signature), `Elf` (ELF64 for AArch64 and x86_64), `Pome` (`Pome.toml` manifest & module
tree loader), and `Target`.
