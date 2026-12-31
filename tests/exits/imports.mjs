import { readFileSync } from 'node:fs';
import { WASI } from 'node:wasi';
import assert from 'node:assert/strict';
const wasi = new WASI({version:'preview1', args: process.argv.slice(2)});
const seen = [];
const {instance} = await WebAssembly.instantiate(readFileSync(process.argv[2]),{
  ...wasi.getImportObject(),
  math:{add(a,b){seen.push('add'); return a+b},mul(a,b){return a*b}},
  env:{
    note(){seen.push('note')},
    bump(a){return a+1n},
    testBytes(a,n,b,m,ok){
      const memory = instance.exports.memory.buffer;
      assert.deepEqual([...new Uint8Array(memory,a,n)],[0,255]);
      assert.equal(new TextDecoder().decode(new Uint8Array(memory,b,m)), 'あ\0b');
      assert.equal(ok,1);
      return 1;
    }
  }
});
assert.equal(wasi.start(instance),0);
assert.deepEqual(seen,['note','add']);
