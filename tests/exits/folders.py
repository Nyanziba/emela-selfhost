"""What `Fs` says about folders that nobody may list or enter. With --run, test an already built binary on another OS."""
from pathlib import Path
import os
import subprocess as sp
import sys
import tempfile

def check(cmd):
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        for name in ('locked/in', 'closed/in', 'hidden'):
            (root / name).mkdir(parents=True)
        for name in ('locked/in/f', 'f'):
            (root / name).write_text('')
        (root / 'link').symlink_to('locked')
        modes = {'locked': 0o311, 'closed': 0o600, 'hidden': 0, 'f': 0}
        for name, mode in modes.items():
            (root / name).chmod(mode)
        try:
            p = sp.run(cmd, cwd=root, capture_output=True, text=True, timeout=20)
        finally:
            for name in modes:
                (root / name).chmod(0o700)
        # The administrator can enter every folder.
        inside = 'True True' if os.geteuid() == 0 else 'False False'
        want = ['locked True True', 'locked/in True True', 'locked/in/f True False', 'closed True True', 'hidden True True',
                'none False False', 'locked/in/.. True True', f'closed/in {inside}', 'f True False', 'link True True',
                'True True']
        assert p.returncode == 0 and p.stderr.splitlines() == [f'"{line}"' for line in want], (cmd, p)
    print('ok folders', *cmd)

if sys.argv[1] == '--run':
    check(sys.argv[2:])
else:
    for target, runner, ext in [('machine', [], ''), ('native', [], ''), ('js', ['node'], '.mjs')]:
        out = (Path('build/exits') / ('folders' + ext)).resolve()
        sp.run([sys.argv[1], 'build', 'tests/exits/folders.emel', '--lib', 'lib', '--target', target, '-o', out], check=True)
        check([*runner, str(out)])
