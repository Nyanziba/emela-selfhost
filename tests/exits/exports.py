"""A JS export can use dbg and SystemConsole, but no process or external effects."""
from pathlib import Path
import subprocess as sp
import sys
import tempfile

with tempfile.TemporaryDirectory(dir='build/exits') as tmp:
    src = Path(tmp) / 'main.emel'
    out = src.with_suffix('.mjs')

    def build(text):
        src.write_text(text + '\n')
        return sp.run([sys.argv[1], 'build', src, '--lib', 'lib', '--target', 'js',
                       '-o', out], capture_output=True, timeout=30)

    exported = '''import Std.Console.{Console, SystemConsole}

fn trace(x: Int) -> Int { dbg(x) }

@export(js, "seen")
pub fn seen(x: Int) -> Int uses {} { dbg(x) }

@export(js, "told")
pub fn told(x: Int) -> Int uses {} {
  with SystemConsole {
    c <- Console
    c.print_line("out")
    c.print_error_line("err")
  }
  trace(x)
}'''
    for program in [exported.replace(' uses {}', ''), exported]:
        p = build(program)
        assert p.returncode == 0, p
    p = sp.run(['node', '--input-type=module', '-e', '''
import {seen, told} from "./main.mjs";
if (seen(1) + told(2) !== 3) throw Error("wrong result");
'''], cwd=tmp, capture_output=True, timeout=5)
    assert (p.returncode, p.stdout, p.stderr) == (0, b'out\n', b'1\nerr\n2\n'), p

    p = build(exported.replace('@export(js, "told")', '') + '\npub fn main() { () }')
    assert p.returncode == 1 and b'Io' in p.stderr, p

    prelude = '''import Std.Console.{Console, SystemConsole}
import Std.Process.{Process, Stdout, Stderr, SystemStdout, SystemStderr, Args, SystemArgs}
import Std.Fs
@external(js, "pull")
fn pull() -> Int
fn relay() -> Int { pull() }
@export(js, "f")
pub fn probe() -> Int'''
    for body in ['pull()', 'relay()', 'dbg(pull())', 'with SystemConsole { pull() }',
                 'with SystemStdout { out <- Stdout\n out.print_line("bad") }\n 1',
                 'with SystemStderr { err <- Stderr\n err.print_line("bad") }\n 1',
                 'with Process { c <- Console\n c.print_line("bad") }\n 1',
                 'with SystemArgs { a <- Args\n List.length(a.list()) }',
                 'if Fs.exists(".") { 1 } else { 0 }']:
        p = build(prelude + ' { ' + body + ' }')
        assert p.returncode == 1 and b'E4301' in p.stderr, (body, p)
    p = build(prelude + ' uses {} { pull() }')
    assert p.returncode == 1, p
    for decl in ['const X = dbg(1)', 'fn f() -> Int uses {} { dbg(1) }']:
        p = build(decl + '\npub fn main() { () }')
        assert p.returncode == 1 and b'Io' in p.stderr, (decl, p)
print('ok export effects')
