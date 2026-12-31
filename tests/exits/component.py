"""Exercise the emitted component with Wasmtime's WASI 0.3 defaults."""
from pathlib import Path
import subprocess as sp
import sys

out = Path('build/exits/cli.wasm')

def build(name, *, environment=False, reject=None, target='wasm'):
    result = sp.run([sys.argv[1], 'build', name, '--lib', 'lib', '--target', target,
                     '--wasi', '0.3', '-o', out], capture_output=True)
    if reject:
        assert result.returncode and reject in result.stderr, (name, result)
        return
    assert result.returncode == 0, result.stderr
    data = out.read_bytes()
    assert data[:8] == bytes.fromhex('0061736d0d000100')
    for item in ('run', 'stdout', 'stderr', 'exit', 'environment'):
        assert (f'wasi:cli/{item}@0.3.0'.encode() in data) == (item != 'environment' or environment)
    assert b'wasi_snapshot_preview1' not in data

command = ['wasmtime', 'run', '-S', 'p3=y', out]

def run(args=(), status=0, stdout=b'', stderr=b''):
    p = sp.run([*command, *args], capture_output=True, timeout=20)
    assert (p.returncode, p.stdout, p.stderr) == (status, stdout, stderr), (p.returncode, p.stdout[:50], p.stderr[:300])

build('tests/programs/bytes_bulk_js.emel')
run(stdout=b'ok bytes\n')
build('tests/programs/exit_code.emel')
run(status=42, stdout=b'to stdout\n', stderr=b'to stderr\n')
build('tests/exits/cli.emel', environment=True)
for args in ([], ['日本語', '', 'a b', 'abc' * 25000]):
    run(args, stdout=''.join(a + '\n' for a in args).encode(), stderr=b'stderr\nsecond\n')
build('tests/exits/pipe.emel', environment=True)
run(['defect'], 101, stderr=b'defect: first\n')
# §16.8.1 specifies dropping subsequent writes for a closed component stream.
with sp.Popen([*command, 'stdout'], stdout=sp.PIPE, stderr=sp.PIPE) as p:
    assert sp.check_output(['head', '-n', '1'], stdin=p.stdout) == b'0123456789' * 6 + b'\n'
    p.stdout.close()
    assert p.stderr.read() == b'defect: continued\n' and p.wait(timeout=20) == 101
empty = out.with_suffix('.emel')
empty.write_text('@external(wasm, "env", "missing")\nfn unused() -> Int uses {}\n')
build(empty)
run()
build('tests/exits/imports.emel', reject=b'has a `wasm` import')
build('tests/exits/cli.emel', reject=b'--wasi requires --target wasm', target='js')
print('ok WASI 0.3')
