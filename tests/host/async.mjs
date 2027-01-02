// A foreign call can complete before suspension, from a later turn,
// or never. Only the waiting fiber owns cancellation and the result.
import assert from 'node:assert/strict';
import { spawnSync } from 'node:child_process';
import { mkdtempSync, mkdirSync, writeFileSync, rmSync, readFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { resolve, join } from 'node:path';

const compiler = resolve(process.argv[2] || 'build/stage2');
const lib = resolve('lib');
const cwd = mkdtempSync(join(tmpdir(), 'emela async '));
const put = (path, text) => writeFileSync(join(cwd, path), text);
function run(program, args, code = 0) {
  const result = spawnSync(program, args, {cwd, encoding:'utf8', timeout:15000});
  assert.ifError(result.error);
  assert.equal(result.status, code, JSON.stringify([args,result.stdout,result.stderr]));
  return result;
}
const start = `import Std.Task
import Std.Clock.{SystemClock}

@external(js, "./wait.mjs", "sleep")
@external(c, "./wait.c", "sleep_for")
suspend fn wait_for(ms: Int) -> Int

effect Sleeper {
  suspend fn value(ms: Int) -> Int
}

handler Timer: Sleeper {
  fn value(ms) { wait_for(ms) }
}

fn doubled(n: Int) -> Int { n * 2 }

`;
function build(target, body) {
  put('p/src/main.emel', start + body);
  run(compiler, ['build', 'p', '--lib', lib, '--target', target, '--out-dir',target]);
  return target === 'js' ? [process.execPath, ['js/main.mjs']] : [join(cwd,'native/main'),[]];
}
try {
  mkdirSync(join(cwd, 'p/src'), {recursive:true});
  put('p/Pome.toml','');
  put('p/src/wait.mjs', `export function sleep(ms, signal) {
  if (ms === -1) return 123;
  if (ms === -2) return new Promise(() => {});
  return new Promise(resolve => {
    const id = setTimeout(() => resolve(ms), ms);
    signal.addEventListener('abort', () => {
      clearTimeout(id);
      process.stdout.write('cancelled ' + ms + '\\n');
    }, {once:true});
  });
}
export function failLater() {
  setTimeout(() => { throw Object.assign(new Error('outside'), {name:'Defect'}); }, 5);
}
`);
  put('p/src/wait.c', `#include "emela.h"
#include <stdio.h>
static void timer(em_task *task, void *arg) { em_complete_int(task, (int32_t)(intptr_t)arg); }
static void stop(em_task *task, void *arg) {
  printf("cancelled %d\\n", (int)(intptr_t)arg);
  em_complete_int(task, 0);
}
void sleep_for(int32_t ms, em_task *task) {
  if (ms == -1) { em_complete_int(task, 123); return; }
  if (ms == -2) return;
  if (ms == -3) { em_complete_int(task, 2); em_complete_int(task, 4); return; }
  if (ms == -4) { em_complete_unit(task); return; }
  em_after(ms, task, timer, (void *)(intptr_t)ms);
  em_on_cancel(task, stop, (void *)(intptr_t)ms);
}
`);
  for (const target of ['js','native']) {
    const main = build(target, `fn main() {
  with Timer, SystemClock {
    s <- Sleeper
    assert s.value(-1) == 123
    assert List.map([2, 1], |n| s.value(n)) == [2, 1]
    assert List.map([4, 5], |n| doubled(n)) == [8, 10]
    assert Task.race([|| s.value(30000), || s.value(2)]) == 2
  }
}
`);
    const ok = run(...main);
    assert.equal(ok.stdout, 'cancelled 30000\n');
    assert.equal(ok.stderr, '');
    if (target === 'js') {
      const js = readFileSync(join(cwd, 'js/main.mjs'), 'utf8');
      assert.match(js, /function\* Timer_value\(/);
      assert.match(js, /function\* List_map\$suspend/);
      assert.match(js, /function List_map\$Int_Int\(/);
    }
    const dead = build(target,'fn main() { _ = wait_for(-2) }\n');
    assert.equal(run(...dead,101).stderr,
      'defect: the host will not complete `wait_for`\nnote: a task waits for `wait_for`\n');
  }
  assert.equal(run(...build('native','fn main() { _ = wait_for(-3) }\n'),101).stderr,
    'defect: the task of external function `wait_for` was completed twice\n');
  assert.equal(run(...build('native','fn main() { _ = wait_for(-4) }\n'),101).stderr,
    'defect: external function `wait_for` was completed with `em_complete_unit`, which does not match its return type\n');
  const outside = build('js', `@external(js, "./wait.mjs", "failLater")
fn fail_later() -> ()

effect Resource { fn value() -> Int }
dyn handler Tracked() -> Resource {
  provide {
    fn value() { 7 }
    release {
      _ = wait_for(5)
      _ = dbg("closed")
    }
  }
}

fn main() {
  with Tracked() {
    fail_later()
    _ = wait_for(30000)
  }
}
`);
  const ended = run(...outside,101);
  assert.equal(ended.stdout,'cancelled 30000\n');
  assert.equal(ended.stderr,'"closed"\ndefect: outside\n');
  console.log('JS and C suspension, specialization, cancellation, exhaustion and cleanup passed');
} finally {
  rmSync(cwd, {recursive:true,force:true});
}
