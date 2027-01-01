"""None of the outputs may replace a local JS input, even through another name."""
from pathlib import Path
import os
import subprocess as sp
import sys
import tempfile

with tempfile.TemporaryDirectory(dir='build/exits') as tmp:
    root = Path(tmp)
    project = root / 'project'
    src = project / 'src'
    src.mkdir(parents=True)
    (project / 'Pome.toml').write_text('[pome]\nname = "example.org/test"\nversion = "1.0.0"\n')
    main = src / 'main.emel'
    host = src / 'main.mjs'
    sibling = src / 'sibling.mjs'
    remarks = src / 'notes.jsonl'
    host.write_text("export {answer} from './sibling.mjs';\n")
    sibling.write_text('export const answer = () => 73;\n')
    remarks.write_bytes(b'')

    def reject(source, out, *args):
        before = {p: p.read_bytes() for p in root.rglob('*') if p.is_file()}
        p = sp.run([sys.argv[1], 'build', source, '--lib', 'lib', '--target', 'js',
                    '-o', out, *args], capture_output=True, timeout=30)
        assert p.returncode == 1 and b'JS input' in p.stderr, p
        assert before == {p: p.read_bytes() for p in root.rglob('*') if p.is_file()}

    def use(path):
        main.write_text(f'''@external(js, "{path}", "answer")
pure fn fetch() -> Int
pub fn main() {{ assert fetch() == 73 }}
''')

    use('./main.mjs')
    reject(main, host)
    reject(project, str(src) + '/./main.mjs')
    reject(project, src / '..' / 'src' / sibling.name)
    reject(project, root / 'out' / 'main.mjs', '--opt-remarks', remarks)
    assert not (root / 'out').exists()
    alias = root / 'alias.mjs'
    alias.symlink_to(sibling.resolve())
    reject(project, alias)
    hard = root / 'hard.mjs'
    os.link(sibling, hard)
    reject(project, hard)
    # An identical copy can itself be a name for the original. Nothing is written to it.
    copies = root / 'linked.mjs.modules' / 'emela_project'
    copies.mkdir(parents=True)
    os.link(host, copies / host.name)
    before = {p: p.read_bytes() for p in src.iterdir()}
    sp.run([sys.argv[1], 'build', project, '--lib', 'lib', '--target', 'js', '-o', root / 'linked.mjs'],
           check=True, timeout=30)
    assert before == {p: p.read_bytes() for p in src.iterdir()}
    assert os.path.samefile(host, copies / host.name)
    # Without a place for the output there are no copies either.
    folder = root / 'taken' / 'folder'
    folder.mkdir(parents=True)
    p = sp.run([sys.argv[1], 'build', project, '--lib', 'lib', '--target', 'js', '-o', folder],
               capture_output=True, timeout=30)
    assert p.returncode == 1 and b'could not write output' in p.stderr, p
    assert [p.name for p in folder.parent.iterdir()] == ['folder']
    outside = root / 'outside.mjs'
    outside.write_bytes(sibling.read_bytes())
    use('../../outside.mjs')
    reject(project.resolve(), outside)
    use(outside.resolve().as_uri())
    reject(main, outside)
    use(outside.resolve())
    reject(main, outside)
    # A generated header never grants permission to replace a direct import.
    use('./main.mjs')
    host.write_text('#!/usr/bin/env node\n/* Made by emelac. */\nexport const answer = () => 73;\n')
    reject(project, host)
    reject(project, copies / host.name)
    for out, args in [
        (src / 'out' / 'main.mjs', ['--out-dir', src / 'out']),
        (src / 'app.mjs', ['-o', src / 'app.mjs']),
        (project / 'dst' / 'main.mjs', ['-o', project / 'dst' / 'main.mjs', '--opt-remarks', src / 'r.jsonl']),
    ]:
        for attempt in range(3):
            sp.run([sys.argv[1], 'build', project, '--lib', 'lib', '--target', 'js', *args],
                   check=True, timeout=30)
            sp.run(['node', out], check=True, timeout=5)
            assert out.read_text().splitlines()[1] == '/* Made by emelac. */'
            files = set(out.parent.rglob('*'))
            if attempt == 0:
                first = files
            else:
                assert files == first, files - first
print('ok JS input protection')
