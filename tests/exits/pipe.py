"""Run from the project root. With --run, test an already built binary on another OS."""
import os
import subprocess as sp
import sys
from pathlib import Path

def check(cmd):
    for mode in ('stdout', 'stderr', 'defect'):
        close_err = mode == 'stderr'
        with sp.Popen([*cmd, mode], stdout=sp.PIPE, stderr=sp.PIPE) as p:
            stream = p.stderr if close_err else p.stdout
            line = sp.check_output(['head', '-n', '1'], stdin=stream)
            stream.close()
            rest = (p.stdout if close_err else p.stderr).read()
            status = p.wait(timeout=20)
            expected = {'stdout': (141, b''), 'stderr': (0, b'done\n'),
                        'defect': (101, b'defect: first\n')}[mode]
            assert (status, rest) == expected, (cmd, mode, status, rest[:200])
            assert line == (b'' if mode == 'defect' else b'0123456789' * 6 + b'\n')
    # The diagnostic itself can hit EPIPE. It must not replace the defect.
    reader, writer = os.pipe()
    os.close(reader)
    try:
        p = sp.run([*cmd, 'defect'], stderr=writer, stdout=sp.PIPE, timeout=20)
        assert (p.returncode, p.stdout) == (101, b''), (cmd, p.returncode)
    finally:
        os.close(writer)
    print('ok pipe', *cmd)

if sys.argv[1] == '--run':
    check(sys.argv[2:])
else:
    for target, runner, ext in [('native', [], ''), ('js', ['node'], '.mjs'),
                                ('wasm', ['node', '--no-warnings', 'tests/exits/wasi.mjs'], '.wasm')]:
        out = Path('build') / ('pipe' + ext)
        sp.run([sys.argv[1], 'build', 'tests/exits/pipe.emel', '--lib', 'lib',
                '--target', target, '-o', out], check=True)
        check([*runner, str(out)])
