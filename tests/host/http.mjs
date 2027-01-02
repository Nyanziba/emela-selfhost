// Run a real client against a loopback fixture without an external connection.
import assert from "node:assert/strict";
import { spawn, spawnSync } from "node:child_process";
import { once } from "node:events";
import { createServer } from "node:http";
import { mkdtempSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";

const compiler = resolve(process.argv[2] || "build/stage2");
const out = mkdtempSync(join(tmpdir(), "emela http "));
const server = createServer(async (req, res) => {
  if (req.url === "/redirect") {
    res.writeHead(302, { Location: "/text" });
  } else if (req.url === "/text") {
    return res.end("a\n#emela-response:猫\n");
  } else if (req.url === "/binary") {
    return res.end(Buffer.of(255, 0));
  } else if (req.url === "/echo") {
    const data = [];
    for await (const c of req) data.push(c);
    res.writeHead(201, { "X-Check": req.headers["x-check"] || "", "Set-Cookie": ["a=1", "b=2"] });
    return res.end(Buffer.concat(data));
  } else {
    res.writeHead(404);
  }
  res.end();
});
try {
  server.listen(0, "127.0.0.1");
  await once(server, "listening");
  const url = "http://127.0.0.1:" + server.address().port;
  for (const target of ["asm", "js", "native"]) {
    const result = spawnSync(compiler, [
      "build", "tests/host/http.emel", "--lib", "lib", "--target", target, "--out-dir", out,
    ], { timeout: 120_000, encoding: "utf8" });
    assert.ifError(result.error);
    assert.equal(result.status, 0, result.stderr);
    const cmd = target === "js" ? [process.execPath, join(out, "main.mjs")] : [join(out, "main")];
    const proc = spawn(cmd[0], [...cmd.slice(1), url], { stdio: "inherit", timeout: 30_000 });
    const [code] = await once(proc, "close");
    assert.equal(code, 0, target);
    console.log(target + " client passed");
  }
} finally {
  server.close();
  rmSync(out, { force: true, recursive: true });
}
