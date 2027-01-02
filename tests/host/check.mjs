// Runs against an actual self-hosted executable. No access to the user's projects is needed.
import assert from "node:assert/strict";
import { spawn, spawnSync } from "node:child_process";
import { once } from "node:events";
import { mkdtempSync, mkdirSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { createInterface } from "node:readline";

const compiler = resolve(process.argv[2] || "build/stage2");
const out = mkdtempSync(join(tmpdir(), "emelac driver "));
const lib = resolve("lib");
function run(command, args, expected = 0) {
  const result = spawnSync(command, args, { encoding: "utf8", timeout: 120_000 });
  assert.ifError(result.error);
  assert.equal(result.status, expected, result.stderr || result.stdout);
  return result;
}

function program(dir, target) {
  switch (target) {
    case "js": return [process.execPath, join(dir, "main.mjs")];
    case "wasm": return ["wasmtime", "run", join(dir, "main.wasm")];
    default: return [join(dir, "main")];
  }
}

async function input(dir, target) {
  const [exe, ...args] = program(dir, target);
  const env = { ...process.env, EMELAC_TEST_VALUE: "a=猫", EMELAC_TEST_EMPTY: "", PWD: "/wrong" };
  delete env.EMELAC_TEST_ABSENT;
  const child = spawn(exe, [...args, process.cwd()], {
    env, stdio: ["pipe", "pipe", "inherit"], timeout: 15_000,
  });
  const ended = once(child, "exit");
  const lines = createInterface({ input: child.stdout })[Symbol.asyncIterator]();
  try {
    child.stdin.write("a猫");
    // Observe output before sending more input or closing the pipe.
    assert.equal((await lines.next()).value, "read 4");
    child.stdin.end(Buffer.alloc(72_323, 0xff));
    let bytes = 4;
    for await (const line of lines) {
      if (line.startsWith("end ")) {
        assert.equal(line, "end 72327");
        assert.equal(bytes, 72_327);
        assert.deepEqual(await ended, [0, null]);
        return;
      }
      assert.match(line, /^read [1-9][0-9]*$/);
      bytes += Number(line.slice(5));
    }
    assert.fail("stream ended without an EOF marker");
  } finally {
    if (child.exitCode === null) child.kill();
  }
}

try {
  const asyncHost = run(process.execPath, ["tests/host/async.mjs", compiler]);
  process.stdout.write(asyncHost.stdout);
  const example = join(out, "library.emel");
  writeFileSync(example, "pub fn twice(n: Int) -> Int { n + n }\n");
  run(compiler, ["check", example, "--lib", lib]);
  run(compiler, ["check", example, "-o", join(out, "should-not-exist")], 1);
  writeFileSync(example, "pub fn twice(n: Int) -> Int { False }\n");
  assert.match(run(compiler, ["check", example, "--lib", lib], 1).stderr, /Main:1:/);
  const badPrint = run(compiler, ["build", "tests/rejected/bad_external_sig.emel", "--lib", lib,
    "--target", "js", "-o", join(out, "invalid.mjs")], 1);
  assert.match(badPrint.stderr, /unsupported `@external` print signature/);
  const jsOnly = "tests/rejected/external_js_only.emel";
  run(compiler, ["check", jsOnly, "--lib", lib, "--target", "native"]);
  const missing = run(compiler, ["build", jsOnly, "--lib", lib, "--target", "native",
    "-o", join(out, "no-binding")], 1);
  assert.match(missing.stderr, /^error\[E5001\]: .*no declaration.*`c`/);
  const leak = run(compiler, ["check", "tests/rejected/escaping_capability.emel", "--lib", lib], 1);
  assert.match(leak.stderr, /capability `c` leaves the `with`/);
  // A capability alias may be held in a nested release, but must not
  // extend the lifetime of its owner beyond the enclosing handler.
  const throughAlias = readFileSync("tests/rejected/escaping_capability.emel", "utf8")
    .replace("with c = Increment", "with Increment, c = Counter");
  writeFileSync(example, throughAlias);
  const alias = run(compiler, ["check", example, "--lib", lib], 1);
  assert.match(alias.stderr, /capability `Increment` leaves the `with`/);
  // These applications must fail during checking, even when no caller
  // reaches the bad declaration. Confirm the reason for the rejection.
  for (const [source, reason] of [
    [`effect Box[T] { fn get() -> T }
handler Bad: Box[Int] { fn get() { "no" } }
fn main() {}\n`, /expected Int, found String/],
    [`import Std.State.{State}
fn main() {
  with State(1) {
    st <- State[String]
    st.set("no")
  }
}\n`, /expected String/],
    [`import Std.State.{State}
fn read() -> Int uses { State[Int] } {
  st <- State[Int]
  st.get()
}
fn main() { _ = read() }\n`, /no .*with.* around handles/],
    [`fn confuse(f: fn() -> Int uses { Int[String] }) -> Int { 0 }
fn main() {}\n`, /unsupported type argument/],
    [`fn ignore() -> Int uses { Int[String] } { 0 }
fn main() {}\n`, /unsupported type argument/],
    [`import Std.State.{State}
fn leak() { with st = State(1) { || st.get() } }
fn main() { _ = leak() }\n`, /leaves the .*with/],
    [`import Std.State.{State}
fn read() -> Int uses { State[Int, String] } {
  st <- State[Int]
  st.get()
}
fn main() {}\n`, /takes 1 type argument/],
    [`import Std.State.{State}
fn main() {
  with st = State(1) {
    st.update(|x| st.get() + x)
  }
}\n`, /callback with/],
    [`effect Box[T] { fn get() -> T }
fn main() {
  x <- Box[Int]
  assert x.get() == 0
}\n`, /no .*with.* around handles/],
    [`effect Box[T] { fn get() -> T }
handler Seven: Box[Int] { fn get() { 7 } }
fn main() {
  with Seven {
    x <- Box[String]
    assert x.get() == "x"
  }
}\n`, /expected Box/],
    [`import Std.State.{State}
fn main() {
  with cell = State(1) {
    add = |n| cell.get() + n
    cell.update(add)
  }
}\n`, /callback with/],
    [`import Std.State.{State}
fn read() -> Int uses { State[Int] } {
  cell <- State[Int]
  cell.update(|n| cell.get() + n)
  cell.get()
}
fn main() {}\n`, /callback with/],
  ]) {
    writeFileSync(example, source);
    const rejected = run(compiler, ["check", example, "--lib", lib], 1);
    assert.match(rejected.stderr, reason);
  }
  const labels = readFileSync("tests/host/labels.emel", "utf8").split("fn main()")[0];
  for (const invalid of [
    'Hits by StrBox',
    'Hits by Held[String](value: "six")',
    'Count by State("four")',
    'Held[Int](value: "six")',
  ]) {
    writeFileSync(example, labels + "fn main() { with " + invalid + " { () } }\n");
    assert.match(run(compiler, ["check", example, "--lib", lib], 1).stderr, /expected (Box|State)\[Int\]/);
  }
  const driver = join(out, "driver");
  run(compiler, ["build", "tests/host/driver", "--lib", lib, "-o", driver]);
  // Exercise the distribution's component and the standalone preview1 path.
  const component = join(out, "component");
  mkdirSync(component);
  run(driver, [resolve("tests/host/component.emel"), lib, component, "component"]);
  const wasm = join(component, "main.wasm");
  assert.deepEqual([...readFileSync(wasm).subarray(0, 8)], [0, 97, 115, 109, 13, 0, 1, 0]);
  const cli = run("wasmtime", ["run", "-S", "p3=y", "--env", "EMELAC_WASI=🌊", wasm, "a b", ""], 23);
  assert.equal(cli.stdout, "ok\n");
  assert.equal(cli.stderr, "diagnostic\n");
  console.log("WASI command component, arguments, environment, streams and exit status passed");
  const source = resolve("tests/host/events.emel");
  const original = readFileSync(source, "utf8");
  for (const target of ["asm", "js", "native", "wasm"]) {
    const dir = join(out, target);
    mkdirSync(dir);
    run(compiler, ["build", "tests/host/markup.emelx", "--lib", lib, "--target", target, "--out-dir", dir]);
    const [markup, ...markupArgs] = program(dir, target);
    run(markup, markupArgs);
    for (const name of ["tasks", "typed_queue", "typed_state", "applied", "labels", "generator", "implicit_loop", "causes"]) {
      run(compiler, ["build", "tests/host/" + name + ".emel", "--lib", lib, "--target", target, "--out-dir", dir]);
      run(markup, markupArgs);
    }
    const foreign = ["build", "tests/host/external.emel", "--lib", lib, "--target", target, "--out-dir", dir];
    if (target === "js") {
      run(compiler, foreign);
      run(markup, markupArgs);
    } else {
      assert.match(run(compiler, foreign, 1).stderr, /external|E5001/);
    }
    if (target !== "wasm") {
      run(compiler, ["build", "tests/host/io.emel", "--lib", lib, "--target", target, "--out-dir", dir]);
      await input(dir, target);
      run(compiler, ["build", "tests/host/command.emel", "--lib", lib, "--target", target, "--out-dir", dir]);
      const [command, ...options] = program(dir, target);
      run(command, options);
      run(compiler, ["build", "tests/host/system.emel", "--lib", lib, "--target", target, "--out-dir", dir]);
      writeFileSync(join(dir, "invalid"), Buffer.from([255]));
      const [host, ...params] = program(dir, target);
      const result = spawnSync(host, [...params, dir], {
        env: { ...process.env, EMELAC_HOST: "猫😺" },
        input: "first 😺\r\n\nlast\n終", encoding: "utf8", timeout: 15_000,
      });
      assert.ifError(result.error);
      assert.equal(result.status, 0, result.stderr || result.stdout);
      assert.equal(result.stdout, "ok\n");
    }
    for (const file of ["tests/programs/user_effects.emel", "tests/programs/rejoin.emel",
      "tests/programs/state.emel", "tests/programs/file_effects.emel",
      "tests/host/regions.emel", "tests/host/clock.emel", "tests/host/random.emel", "tests/host/release.emel"]) {
      run(compiler, ["build", file, "--lib", lib, "--target", target, "--out-dir", dir]);
      const [programPath, ...options] = program(dir, target);
      const startedAt = Date.now();
      const result = run(programPath, options);
      if (file.endsWith("clock.emel")) {
        const [epoch, elapsed] = result.stderr.trim().split("\n").map(Number);
        assert.ok(epoch >= startedAt - 1000 && epoch <= Date.now() + 1000, result.stderr);
        assert.ok(elapsed >= 20 && elapsed <= Date.now() - startedAt + 1000, result.stderr);
      }
      if (file.endsWith("release.emel")) {
        assert.equal(result.stdout, [
          "open outer", "ready one", "open inner", "ready two", "close inner", "caught",
          "ready three", "close outer", "",
        ].join("\n"));
        run(compiler, ["test", file, "--lib", lib, "--target", target, "--out-dir", dir]);
        const failed = run(programPath, options, 1);
        assert.equal(failed.stdout, [
          "open outer", "close outer", "Main.runs_after_the_defect ... ok", "",
        ].join("\n"));
        assert.equal(failed.stderr, "Main.cleans_up_a_defect ... FAILED: defect: broken\n");
      }
    }
    run(driver, [source, lib, dir, target]);
    const [exe, ...args] = program(dir, target);
    const { stdout, stderr } = run(exe, args);
    assert.equal(stderr, "");
    const events = stdout.trimEnd().split("\n").map(line => {
      assert.ok(line.startsWith("\x1eemela-test "));
      return JSON.parse(line.slice(12));
    });
    assert.deepEqual(events, [
      { event: "result", name: "run_pass", outcome: "ok" },
      { event: "result", name: "run_defect", outcome: "defect", message: "oops\n\"猫\"\x1e" },
      { event: "result", name: "run_error", outcome: "error", message: 'Invalid(message: "bad")' },
      { event: "done" }
    ]);
    assert.equal(readFileSync(source, "utf8"), original);
    console.log(target + " passed");
  }
} finally {
  rmSync(out, { recursive: true, force: true });
}
