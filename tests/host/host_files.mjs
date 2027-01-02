// A host may exchange bytes and strings, but a check must never evaluate the host.
import assert from "node:assert/strict";
import { spawnSync } from "node:child_process";
import { existsSync, mkdirSync, mkdtempSync, readFileSync, renameSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";

const compiler = resolve(process.argv[2] || "build/stage2");
const lib = resolve("lib");
const root = mkdtempSync(join(tmpdir(), "host files "));
const dir = join(root, "project");
function run(cmd, args, expected = 0) {
  const r = spawnSync(cmd, args, {cwd: root, encoding: "utf8", timeout: 30000});
  assert.ifError(r.error);
  assert.equal(r.status, expected, JSON.stringify([args, r.status, r.stdout, r.stderr]));
  return r;
}
function put(path, contents) {
  writeFileSync(join(dir, path), contents);
}
function build(target, expected = 0) {
  return run(compiler, ["build", "project", "--lib", lib, "--target", target,
    "--out-dir", target], expected);
}
try {
  mkdirSync(join(dir, "src"), {recursive: true});
  put("Pome.toml", "");
  const main = `import Std.Bytes.{Bytes}

@external(js, "./code #1.mjs", "echo")
@external(c, "./code one.c", "echo")
pure fn echo(v: Bytes) -> Bytes

@external(js, "./code #1.mjs", "name")
@external(c, "./code one.c", "name")
pure fn name(s: String) -> String

fn main() {
  assert name("資料") == "資料�"
  assert echo(Bytes.hex("00ff03")) == Bytes.hex("00ff03")
}
`;
  put("src/main.emel", main);
  run(compiler, ["check", "project", "--lib", lib]);
  assert.match(build("js", 1).stderr, /E9002/);
  put("src/code #1.mjs", `import { tag } from "./tag.mjs";
    export const name = s => s + tag;
    export const echo = b => b;
    console.log("executed");
  `);
  put("src/tag.mjs", 'export const tag = "\\uD800";');
  put("src/code one.c", `#include "emela.h"
#include <stdlib.h>
#include <string.h>
char *name(const char *s) {
  size_t n = strlen(s);
  char *out = malloc(n + 3);
  memcpy(out, s, n);
  out[n] = (char)0xe1;
  out[n + 1] = (char)0x80;
  out[n + 2] = 0;
  return out;
}
em_bytes echo(const uint8_t *data, size_t len) {
  em_bytes out = {malloc(len), len};
  memcpy(out.data, data, len);
  return out;
}
`);
  assert.equal(build("js").stdout, "");
  renameSync(join(root, "js"), join(root, "moved"));
  assert.equal(existsSync(join(root, "moved/emela_project/main.emel")), false);
  assert.equal(run(process.execPath, ["moved/main.mjs"]).stdout, "executed\n");
  build("native");
  run(join(root, "native/main"), []);
  put("src/main.emel", main.replace('name("資料")', 'name("a\\u{0}b")'));
  build("native");
  assert.match(run(join(root, "native/main"), [], 101).stderr, /a string passed to C contains U\+0000/);
  put("src/main.emel", main.replace('"./code one.c", "echo"', '"./code one.c", "echo();"'));
  assert.match(build("native", 1).stderr, /E5001/);
  assert.equal(readFileSync(join(root, "native/emela.h"), "utf8").includes("struct em_bytes"), true);
  console.log("moved JS files, C prototype, byte ownership, invalid strings and C identifiers passed");
} finally {
  rmSync(root, {recursive: true, force: true});
}
