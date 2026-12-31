# WASI TCP linker for Emela 0.30.0

The official compiler handles the application's effects and suspension. This tool, built by
emela-selfhost, adds WASI 0.2.3 sockets and streams to its WASI 0.3 command. The resulting
component opens outgoing IPv4 TCP connections with no relay process. It uses blocking I/O,
so the guest scheduler cannot run other fibers while a socket call is waiting.

## Build and run

Use Node.js for the bootstrap, Emela 0.30.0 for the guest, wasm-tools 1.264.0 to print and
assemble the component, and Wasmtime 52.0.0 to run it. Run from the repository root with
a guest containing the v1 stub. The [PgClient example](https://github.com/Nyanziba/emela-pg-client)
also needs a CA file, connection settings and a PostgreSQL server.

```sh
mkdir -p build
node seed/emelac.mjs build . --target native -o build/stage1
build/stage1 build tools/wasi_tcp --lib lib --target native -o build/wasi-tcp
build/stage1 test tools/wasi_tcp --lib lib --target native -o build/test-wasi-tcp
build/test-wasi-tcp
emela build --target wasm --out-dir build/guest "$GUEST"
wasm-tools print build/guest/main.wasm -o build/input.wat
build/wasi-tcp build/input.wat build/linked.wat
wasm-tools parse build/linked.wat -o build/client.wasm
wasm-tools validate --features all build/client.wasm
wasmtime run -S p3=y -S inherit-network=y -S tcp=y build/client.wasm
```

Grant network access only to trusted guests. The runtime controls address permissions.
The linker expects canonical, unmodified printer output from a trusted build. It accepts
one exact relocation stub in the command's main core module. Unknown compiler or printer
layouts and repeated linking are rejected. The adapter adds a second table with one slot
and installs the dispatch function after instantiation. Existing function and table
indices stay intact. The stub traps if the unlinked guest calls it.

## Guest ABI v1

Use a single definition with the following body. The reserved opcode keeps the function
out of the inliner. The trap keeps literal calls out of compile-time evaluation.

```emela
fn invoke(op: Int, a: Int, b: Int) -> Int {
  if op == 1413697585 { invoke(a, b, -1) } else { panic("wasi-tcp requires the selfhost linker") }
}
```

The adapter owns a private memory. Read results before the next operation. Its first 16
bytes hold one canonical result. Bytes 16–19 hold IPv4 octets and 20–21 hold the port in
little-endian order. Bytes 32–4127 hold one transfer. The adapter accepts a maximum of
4096 bytes per blocking call. Keep operations serial and close all owned resources.

| Op | Arguments | Return or effect |
| --- | --- | --- |
| 0 | — | ABI version 1 |
| 1 | — | Network handle |
| 2 | — | Create IPv4 TCP socket, handle at offset 4 |
| 3 | socket, network | Start connecting to the endpoint in memory |
| 4 | socket | Pollable handle |
| 5 | pollable | Block until ready |
| 6 | socket | Finish connecting, input and output handles at offsets 4 and 8 |
| 7 | input, maximum | Blocking read, result pointer and size at offsets 4 and 8 |
| 8 | output, size | Blocking write and flush from offset 32 |
| 9–14 | handle | Drop network, socket, pollable, input, output or I/O error respectively |
| 15, 16 | offset | Read a little-endian return word or a byte respectively |
| 17 | offset, byte | Store an endpoint or transfer byte |

Operations 2, 3, 6, 7 and 8 return the WASI result tag, zero on success. A socket error
is at offset 4, except for start-connect at offset 1. On would-block (8) poll again. A
stream error at offset 4 is either last-operation-failed (0, owned error at offset 8) or
closed (1). Unsupported opcodes and out-of-bounds buffer access return -1. The guest
handles all protocol framing, certificate verification, TLS and authentication.
