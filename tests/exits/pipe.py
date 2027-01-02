"""Run from the project root. With --run, test an already built binary on another OS."""
import os
import signal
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
    # A normal termination signal retains the OS disposition. Keep stdout
    # open so this cannot be mistaken for a broken pipe.
    with sp.Popen([*cmd, 'stdout'], stdout=sp.PIPE, stderr=sp.PIPE) as p:
        assert p.stdout.readline() == b'0123456789' * 6 + b'\n'
        p.terminate()
        status = p.wait(timeout=20)
        assert status in (-signal.SIGTERM, 128 + signal.SIGTERM), (cmd, status)
        assert not p.stderr.read()
    print('ok pipe and SIGTERM', *cmd)

if sys.argv[1] == '--run':
    check(sys.argv[2:])
else:
    for target, runner, ext in [('machine', [], ''), ('native', [], ''), ('js', ['node'], '.mjs'),
                                ('wasm', ['node', '--no-warnings', 'tests/exits/wasi.mjs'], '.wasm')]:
        out = Path('build') / ('pipe' + ext)
        sp.run([sys.argv[1], 'build', 'tests/exits/pipe.emel', '--lib', 'lib',
                '--target', target, '-o', out], check=True)
        check([*runner, str(out)])
        if target in ('machine', 'native'):
            sp.run([sys.argv[1], 'build', 'tests/exits/child.emel', '--lib', 'lib',
                    '--target', target, '-o', out], check=True)
            child = sp.run([out], capture_output=True, timeout=10)
            assert (child.returncode, child.stdout, child.stderr) == (0, b'y\n', b''), child
