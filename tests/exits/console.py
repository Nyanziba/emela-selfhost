"""Delay both pipe readers until Node has tried to write more than a pipe can hold."""
from pathlib import Path
import os
import pty
import select
import subprocess as sp
import sys
import tempfile
import time

data = ('0123456789あ\0' * 32769 + '\n').encode()
with tempfile.TemporaryDirectory(dir='build/exits') as tmp:
    root = Path(tmp)
    (root / 'timer.mjs').write_text('''export function start() {
  for (const delay of [5, 10]) {
    setTimeout(() => { throw Error("late"); }, delay);
    Promise.reject(Error("rejected"));
  }
  setTimeout(() => console.log("later"), 20);
}
export function micro() {
  Promise.resolve().then(() => console.log("micro"));
}
export function cork() {
  for (const stream of [process.stdout, process.stderr]) {
    stream.cork();
    stream.cork();
    stream.write("pending");
  }
}
''')
    src = root / 'console.emel'
    out = root / 'main.mjs'
    for mode, status, ending in [
        ('code', 23, 'start()\n  Process.exit_code(23)'),
        ('normal', 0, 'start()'),
        ('defect', 101, 'start()\n  panic("stop")'),
        ('micro', 101, 'micro()\n  panic("stop")'),
        ('cork', 101, 'cork()\n  panic("stop")'),
        ('cork-code', 23, 'cork()\n  Process.exit_code(23)'),
    ]:
        result = '' if mode == 'normal' else ' -> ExitCode'
        text = ('''import Std.Process.{ExitCode, Process}

@external(js, "console.log")
pure fn log(s: String) -> ()

@external(js, "console.error")
pure fn err(s: String) -> ()

@external(js, "./timer.mjs", "start")
pure fn start() -> ()

@external(js, "./timer.mjs", "micro")
pure fn micro() -> ()

@external(js, "./timer.mjs", "cork")
pure fn cork() -> ()

pub fn main()''' + result + r''' {
  s = String.concat(List.map(List.range(0, 32769), |_| "0123456789あ\u{0}"))
  log(s)
  err(s)
  ''' + ending + '\n}\n')
        if mode.startswith('cork') or mode == 'micro':
            text = text.replace('  log(s)\n  err(s)\n', '')
        src.write_text(text)
        sp.run([sys.argv[1], 'build', src, '--target', 'js', '--lib', 'lib', '-o', out],
               check=True, timeout=30)
        with sp.Popen(['node', out], stdout=sp.PIPE, stderr=sp.PIPE) as p:
            time.sleep(0.15)
            try:
                stdout, stderr = p.communicate(timeout=10)
            except sp.TimeoutExpired:
                p.kill()
                p.communicate()
                raise
        assert p.returncode == status, (mode, p.returncode, stderr[-200:])
        if mode == 'micro':
            assert (stdout, stderr) == (b'micro\n', b'defect: stop\n')
        elif mode == 'cork':
            # Nobody waits for what the host itself holds back.
            assert (stdout, stderr) == (b'', b'defect: stop\n')
        elif mode == 'cork-code':
            assert stdout in (b'', b'pending') and stderr in (b'', b'pending')
        elif mode == 'defect':
            # `stderr` holds 500 KB until the reader wakes up, so a 20 ms timer may fire before stderr drains.
            assert stdout in (data, data + b'later\n') or data.startswith(stdout)
            # The diagnostic comes at once, also before what the host has queued.
            assert stderr.count(b'defect: stop\n') == 1 and stderr.replace(b'defect: stop\n', b'') == data
        else:
            assert (stdout, stderr) == (data + b'later\n', data)
    src.write_text('''@external(js, "./timer.mjs", "start")
pure fn start() -> ()
pub fn main() {
  start()
  panic("stop")
}
''')
    (root / 'timer.mjs').write_text('export const start = () => queueMicrotask(() => console.error("micro"));')
    sp.run([sys.argv[1], 'build', src, '--target', 'js', '--lib', 'lib', '-o', out], check=True, timeout=30)
    p = sp.run(['node', out], capture_output=True, timeout=3)
    assert (p.returncode, p.stderr) == (101, b'defect: stop\nmicro\n'), p
    # As signal-exit does it: it puts a function in the place of `emit`, and later the old one.
    HOOK = 'const emit = process.emit; process.emit = function (...a) { return emit.apply(this, a); };'
    def replaced(stream):
        return f'Object.defineProperty(process, "stdout", {{ value: {stream} }}); setInterval(() => {{}}, 100);'
    for mode, status, action in [
        ('end', 101, 'process.stdout.end(); setInterval(() => {}, 100);'),
        ('mute', 101, 'process.stdout.write = () => true; setInterval(() => {}, 100);'),
        ('terminal', 101, 'process.stdout.end(); setInterval(() => {}, 100);'),
        ('promise', 3, 'Promise.resolve().then(() => process.exit(3));'),
        ('tick', 3, 'process.nextTick(() => process.exit(3));'),
        ('timer', 101, 'setTimeout(() => process.exit(3), 1);'),
        ('code', 7, 'process.on("exit", () => { process.exitCode = 7; }); setTimeout(() => process.exit(3), 1);'),
        ('argument', 101, 'process.on("exit", c => { process.exitCode = c; }); setTimeout(() => process.exit(3), 1);'),
        ('many', 101, 'for (let i = 0; i < 10; i++) process.on("exit", () => {}); setTimeout(() => process.exit(3), 1);'),
        ('exit', 8, 'process.on("exit", () => process.exit(8)); Promise.resolve().then(() => process.exit(3));'),
        ('remove', 3, 'queueMicrotask(() => { process.removeAllListeners("exit"); process.exit(3); });'),
        ('add', 8, 'process.nextTick(() => { process.prependListener("exit", () => process.exit(8)); process.exit(3); });'),
        ('throw', 101, 'process.on("exit", () => { throw Error("late"); }); queueMicrotask(() => process.exit(3));'),
        ('unasked', 3, 'const exit = process.exit; queueMicrotask(() => { process.removeAllListeners("exit"); exit(3); });'),
        ('saved', 101, 'const exit = process.exit; setTimeout(() => exit(3), 1);'),
        ('fixed', 101, 'Object.defineProperty(process, "exit", { writable: false }); setInterval(() => {}, 100);'),
        ('own', 7, 'const exit = process.exit; process.exit = () => exit(7);'),
        ('first', 7, 'queueMicrotask(() => process.prependListener("exit", () => { process.exitCode = 7; }));'),
        ('first-timer', 7, 'queueMicrotask(() => process.prependListener("exit", () => { process.exitCode = 7; }));'
            + 'setTimeout(() => process.exit(3), 1);'),
        ('first-drain', 101, 'let n = 0; setTimeout(() => process.prependListener("exit", () => writeSync(2, "exit:" + (++n) + "\\n")), 1);'),
        ('cork-timer', 3, 'process.stderr.cork(); process.stderr.write("!"); setTimeout(() => process.exit(3), 10);'
            + 'setTimeout(() => process.stderr.uncork(), 50);'),
        ('cork-tick', 3, 'process.stderr.cork(); process.stderr.write("!"); process.nextTick(() => process.exit(3));'),
        ('later-cork-stdout', 101, 'setImmediate(() => process.stdout.cork()); setInterval(() => {}, 100);'),
        ('drain-cleanup', 101, 'process.stdout.write("!", () => { process.removeAllListeners("exit"); process.exit(3); });'),
        ('drain-remove', 101, 'process.on("removeListener", name => { if (name === "exit") process.exit(6); });'),
        ('drain-twice', 101, 'let n = 0; process.stdout.write("!", () => { process.prependListener("exit", c => { writeSync(2, "e=" + c + ":" + (++n) + "\\n"); process.exitCode = 7; }); process.exit(3); });'),
        ('late-on', 101, 'process.stdout.write("!", () => { process.on("exit", c => { writeSync(2, "e=" + c + "\\n"); process.exitCode = 7; }); process.exit(3); });'),
        ('finish-max10', 101, 'for (let i = 0; i < 10; i++) process.stdout.on("finish", () => {}); process.stdout.end();'),
        ('stderr-end-timer', 101, 'process.stderr.write("y".repeat(320000)); process.stderr.end(); setTimeout(() => process.exit(3), 10);'),
        ('limit', 101, 'process.setMaxListeners(2); process.on("beforeExit", () => {}); process.on("beforeExit", () => {});'
            + 'process.on("exit", () => writeSync(2, "m=" + process.getMaxListeners() + "\\n"));'),
        ('refuse', 101, 'process.on("newListener", () => { throw Error("late"); });'),
        ('restored', 3, HOOK + 'queueMicrotask(() => { process.emit = emit; process.exit(3); });'),
        ('restored-late', 101, HOOK + 'setTimeout(() => { process.emit = emit; process.exit(3); }, 1);'),
        ('object', 101, replaced('{ writable: true, writableLength: 1, write(s, f) { process.nextTick(f); } }')),
        ('unread', 101, replaced('new PassThrough()') + 'process.stdout.write("x".repeat(80000));'),
        ('getter', 101, 'Object.defineProperty(process, "stdout", { get() { throw Error("late"); } });'),
    ]:
        log = 'console.log("x".repeat(320000));' if mode in (
            'end', 'mute', 'timer', 'code', 'argument', 'many', 'unasked', 'saved', 'first-timer', 'first-drain',
            'later-cork-stdout', 'drain-cleanup', 'drain-remove', 'drain-twice', 'late-on', 'finish-max10',
            'limit', 'restored', 'restored-late') else ''
        (root / 'timer.mjs').write_text(
            'import { writeSync } from "node:fs"; import { PassThrough } from "node:stream"; export function start() {' + log + action + '}')
        sp.run([sys.argv[1], 'build', src, '--target', 'js', '--lib', 'lib', '-o', out],
               check=True, timeout=30)
        if mode == 'terminal':
            ours, theirs = pty.openpty()
            try:
                p = sp.run(['node', out], stdin=theirs, stdout=theirs, stderr=theirs, timeout=3)
                assert p.returncode == status and select.select([ours], [], [], 1)[0], p
                assert os.read(ours, 1000) == b'defect: stop\r\n'
            finally:
                os.close(ours)
                os.close(theirs)
            continue
        with sp.Popen(['node', out], stdout=sp.PIPE, stderr=sp.PIPE) as p:
            try:
                if mode == 'stderr-end-timer':
                    time.sleep(0.05)
                    _, err = p.communicate(timeout=3)
                    assert p.returncode == status and err.count(b'defect: stop\n') == 1, (mode, p.returncode, err[:200])
                else:
                    p.wait(timeout=3)
                    want_err = b'defect: stop\nm=2\n' if mode == 'limit' else b'defect: stop\n'
                    assert (p.returncode, p.stderr.read()) == (status, want_err), mode
            finally:
                p.kill()
    # In a worker Node.js itself ends stderr when the host ends the worker, and the launcher comes after the host.
    (root / 'worker.mjs').write_text('''import { Worker } from "node:worker_threads";
new Worker(process.argv[2]).on("exit", code => { process.exitCode = code; });
''')
    for status, action in [(101, ''), (101, 'queueMicrotask(() => process.exit(3));'),
                           (101, 'process.nextTick(() => process.exit(3));'),
                           (7, 'process.on("exit", () => { process.exitCode = 7; });')]:
        (root / 'timer.mjs').write_text('''export function start() {
  for (let i = 0; i < 5; i++) process.stdout.write("x".repeat(64000));
  ''' + action + '}')
        sp.run([sys.argv[1], 'build', src, '--target', 'js', '--lib', 'lib', '-o', out], check=True, timeout=30)
        p = sp.run(['node', root / 'worker.mjs', out.resolve()], capture_output=True, timeout=10)
        assert (p.returncode, p.stdout, p.stderr) == (status, b'x' * 320000, b'defect: stop\n'), (action, p)
print('ok console pipes')
