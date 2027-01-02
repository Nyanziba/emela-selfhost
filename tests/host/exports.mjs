// Importing a JS module calls no user code until explicitly asked.
import assert from "node:assert/strict";
import { spawnSync } from "node:child_process";
import { mkdirSync, mkdtempSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { pathToFileURL } from "node:url";

const root = mkdtempSync(join(tmpdir(), "emela module "));
const compiler = resolve(process.argv[2] || "build/stage2");
function emit(file, name, error = null) {
  const dir = join(root, name);
  const build = spawnSync(compiler, [
    "build", file, "--lib", "lib", "--target", "js", "--out-dir", dir,
  ], { encoding: "utf8", timeout: 120_000 });
  assert.ifError(build.error);
  assert.equal(build.status, error ? 1 : 0, build.stderr);
  if (error) assert.match(build.stderr, error);
  return pathToFileURL(join(dir, "main.mjs"));
}
try {
  const api = await import(emit("tests/host/exports.emel", "library"));
  assert.equal(api.hidden, undefined);
  assert.equal(api.message("🐈", true), "Emela: 🐈");
  assert.equal(api.message("猫", false), "猫");
  assert.equal(api.default.added(1n), 4n);
  assert.equal(api.inc(255), 255);
  assert.throws(() => api.inc(256), TypeError);
  assert.throws(() => api.inc(-1), TypeError);
  assert.throws(() => api.identity("bad"), TypeError);
  const bytes = Uint8Array.of(0, 255, 89, 1);
  assert.deepEqual(api.identity(bytes), bytes);
  const strings = ["é", "猫", "😺"];
  assert.deepEqual(api.strings(strings), ["😺", "猫", "é"]);
  assert.deepEqual(strings, ["é", "猫", "😺"]);
  const dir = join(root, "project");
  mkdirSync(join(dir, "src"), { recursive: true });
  writeFileSync(join(dir, "Pome.toml"), "");
  writeFileSync(join(dir, "src/adapter.emel"), [
    '@export(js, "adjust")',
    'pub fn apply(f: fn(Int) -> Int fails {} uses {}, n: Int) -> Int { f(n) }',
    "",
  ].join("\n"));
  const file = join(dir, "src/main.emel");
  writeFileSync(file, 'import Adapter\n@entry(Adapter.apply)\npub fn change(n: Int) -> Int { n + 4 }\n');
  const adapted = await import(emit(dir, "custom"));
  assert.equal(adapted.adjust(3), 7);
  writeFileSync(file, 'import Adapter\n@entry(Adapter.apply)\npub fn bad() -> String { "bad" }\n');
  emit(dir, "bad", /E5105/);
  writeFileSync(file, '@export(js, "same")\npub fn foo() -> Int { 3 }\n@export(js, "same")\npub fn bar() -> Int { 4 }\n');
  emit(dir, "duplicate", /E5103/);
  writeFileSync(file, '@export(js, "bad")\npub fn bad(xs: List[Int]) -> Int { List.length(xs) }\n');
  emit(dir, "boundary", /E5101/);
  writeFileSync(file, 'fn main() { panic("only when called") }\n');
  const imported = await import(emit(dir, "launcher"));
  assert.equal(typeof imported.main, "function");
  assert.throws(() => imported.main());
  console.log("JS named and default exports, typed arrays, custom entry and error cases passed");
} finally {
  rmSync(root, { recursive: true, force: true });
}
