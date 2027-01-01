"""Delay both pipe readers until Node has tried to write more than a pipe can hold."""
from pathlib import Path
import subprocess as sp
import sys
import tempfile
import time

data = ('0123456789あ\0' * 32769 + '\n').encode()
with tempfile.TemporaryDirectory(dir='build/exits') as tmp:
    root = Path(tmp)
    (root / 'timer.mjs').write_text('export function start() { setInterval(() => {}, 1000); }\n')
    src = root / 'console.emel'
    out = root / 'main.mjs'
    for mode, status, ending in [
        ('code', 23, 'start()\n  Process.exit_code(23)'),
        ('normal', 0, '()'),
        ('defect', 101, 'panic("stop")'),
    ]:
        result = '' if mode == 'normal' else ' -> ExitCode'
        src.write_text('''import Std.Process.{ExitCode, Process}

@external(js, "console.log")
pure fn log(s: String) -> ()

@external(js, "console.error")
pure fn err(s: String) -> ()

@external(js, "./timer.mjs", "start")
pure fn start() -> ()

pub fn main()''' + result + r''' {
  s = String.concat(List.map(List.range(0, 32769), |_| "0123456789あ\u{0}"))
  log(s)
  err(s)
  ''' + ending + '\n}\n')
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
        expected = data + (b'defect: stop\n' if mode == 'defect' else b'')
        assert (p.returncode, stdout, stderr) == (status, data, expected), (
            mode, p.returncode, len(stdout), len(stderr))
print('ok console pipes')
