// Wasmtime 52 rejects preview1 proc_exit(141) as an invalid exit status.
// Node's preview1 host passes the full exit code through to the parent.
import { WASI } from 'node:wasi';
import { readFileSync } from 'node:fs';
const wasi = new WASI({ version: 'preview1', args: process.argv.slice(2) });
const { instance } = await WebAssembly.instantiate(readFileSync(process.argv[2]), wasi.getImportObject());
process.exitCode = wasi.start(instance);
