"""None of the outputs may replace a local JS input, even through another name."""
from pathlib import Path
import os
import shutil
import subprocess as sp
import sys
import tempfile

with tempfile.TemporaryDirectory(dir='build/exits') as tmp:
    root = Path(tmp)
    project = root / 'emela_project'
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

    def snapshot(folder):
        return {p: p.read_bytes() if p.is_file() else None for p in folder.rglob('*')}

    def reject(source, out, *args, command='build', target='js', why=None, made=None):
        before = snapshot(root)
        options = ['-o', out] if out else []
        p = sp.run([sys.argv[1], command, source, '--lib', 'lib', '--target', target,
                    *options, *args], capture_output=True, timeout=5)
        assert p.returncode == 1 and any(w in p.stderr for w in ([why] if why else [b'JS input', b'whose JS modules'])), p
        if made:
            made.rmdir()
        assert before == snapshot(root)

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
    # Even an identical copy cannot share its inode with the original.
    copies = root / 'linked.mjs.modules' / 'emela_project'
    copies.mkdir(parents=True)
    os.link(host, copies / host.name)
    before = {p: p.read_bytes() for p in src.iterdir()}
    p = sp.run([sys.argv[1], 'build', project, '--lib', 'lib', '--target', 'js', '-o', root / 'linked.mjs'],
               capture_output=True, timeout=5)
    assert p.returncode == 1 and b'unsafe JS module path' in p.stderr, p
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
    sibling.write_bytes(host.read_bytes())
    host.write_text("export {answer} from './sibling.mjs';")
    reject(project, sibling)
    reject(project, None, '--out-dir', src)
    reject(project, None, '--out-dir', src / 'out')
    reject(project, src / 'app.mjs')
    reject(project, root / 'dst' / 'out.mjs', '--opt-remarks', src / 'r.jsonl')
    reject(project, project / 'missing' / '..' / 'src' / 'out.mjs')
    (src / 'out').mkdir()
    link = root / 'link'
    link.symlink_to((src / 'out').resolve())
    reject(project, link / 'new' / 'app.mjs')
    reject(project, link / '..' / 'app.mjs')
    (root / 'outside').mkdir()
    (src / 'external').symlink_to((root / 'outside').resolve())
    reject(project, root / 'outside' / 'app.mjs', why=b'src/external`, whose JS modules')
    # There can be thousands of folders, and every one of them can be a link.
    for i in range(450):
        (src / 'many' / f'a-folder-with-a-long-name-{i}').mkdir(parents=True)
    reject(project, root / 'outside' / 'app.mjs', why=b'src/external`, whose JS modules')
    (src / 'external').unlink()
    sp.run([sys.argv[1], 'build', project, '--lib', 'lib', '--target', 'js', '-o', root / 'outside' / 'app.mjs'],
           check=True, timeout=5)
    for name in ['new/', 'new/.', 'new/..']:
        for target in ['js', 'linux-arm64']:
            reject(project, str(root / 'outside') + '/' + name, target=target, why=b'it is the name of a folder')
    (root / 'overlap.mjs.modules').symlink_to(project.resolve())
    reject(project, root / 'overlap.mjs')
    # The project itself can be under the reserved directory, even without a link.
    reserved = root / 'under.mjs.modules'
    reserved.mkdir()
    moved = project.rename(reserved / 'project')
    reject(moved, root / 'under.mjs')
    moved.rename(project)

    for path in [src / 'emela_project' / 'host.mjs', src / 'emela_core' / 'x.mjs']:
        path.parent.mkdir()
        path.write_text('export const value = 36;')
    host.write_text("""import {value as a} from './emela_project/host.mjs';
import {value as b} from './emela_core/x.mjs';
export const answer = () => a + b + 1;
""")
    (project / 'main.mjs').write_text('// hand-written')
    before = snapshot(project)
    sp.run([Path(sys.argv[1]).resolve(), 'build', '.', '--lib', Path('lib').resolve(),
            '--target', 'js', '--out-dir', '..'], cwd=project, check=True, timeout=5)
    assert before == snapshot(project)
    sp.run(['node', root / 'main.mjs'], check=True, timeout=5)

    # No tree is copied for a single file or a project without relative imports.
    host.write_text('export const answer = () => 73;')
    for source in [main, project]:
        if source == project:
            use(host.resolve().as_uri())
        sp.run([sys.argv[1], 'build', source, '--lib', 'lib', '--target', 'js',
                '-o', src / 'app.mjs'], check=True, timeout=5)
        sp.run(['node', src / 'app.mjs'], check=True, timeout=5)
    notes = root / 'notes.jsonl'
    os.link(host, notes)
    uri = host.resolve().as_uri()
    for specifier in ['./main.mjs', str(host.resolve()), uri + '?v=1', uri.replace('file://', 'FILE://LocalHost'),
                      str(host.resolve()).replace('main', r'ma\tin'), uri.replace('/main.mjs', '//%2E./main.mjs')]:
        # There is no file with the other two names, which nothing else may care about.
        main.write_text(f'''@external(js, "{specifier}", "answer")
pure fn unused() -> Int
@external(js, "./bad\\u{{0}}.mjs", "answer")
pure fn no_name() -> Int
@external(js, "./{'a' * 5000}", "answer")
pure fn too_long() -> Int
pub fn main() {{ () }}
@test
fn check() {{ assert True }}
''')
        for command in ['build', 'test']:
            reject(project, host, command=command)
            reject(main, host, command=command)
            reject(project, root / 'output.mjs', '--opt-remarks', notes, command=command)
            reject(project, host, command=command, target='linux-arm64')
    # A link decides where the `..` after it leads to. A link to `new` leads to something only when `new` is there.
    (root / 'jump').symlink_to((src / 'out').resolve())
    (root / 'later').symlink_to(src.resolve() / 'new')
    for target in ['js', 'linux-arm64']:
        reject(project, str(root / 'jump') + '/../new/../main.mjs', target=target)
        reject(project, str(src / 'new') + '/../../../later/../main.mjs', target=target, made=src / 'new')
    # An input can be a link as well that leads to something only when a folder is made: for the program, for the
    # remarks, or for the copies.
    unused = main.read_text()
    use(src.resolve().as_uri() + '/later.mjs')
    (src / 'later.mjs').symlink_to('new/../main.mjs')
    for source in [project, main]:
        reject(source, str(src / 'new') + '/../main.mjs', made=src / 'new')
        reject(source, str(src / 'new') + '/../main.mjs', command='test', made=src / 'new')
    (src / 'later.mjs').unlink()
    written = root / 'written.mjs'
    written.write_bytes(host.read_bytes())
    # The folder of the remarks can be one that cannot be made before the one of the copies.
    (root / 'hop').symlink_to('written.mjs.modules')
    for way, options in [('new/../written.mjs', ['--opt-remarks', root / 'new' / 'r.jsonl']),
                         ('written.mjs.modules/../written.mjs', []),
                         ('written.mjs.modules/new/../../written.mjs', ['--opt-remarks', root / 'hop' / 'new' / 'r.jsonl'])]:
        (root / 'later.mjs').symlink_to(way)
        main.write_text(f'''@external(js, "{(root.resolve() / 'later.mjs').as_uri()}", "answer")
pure fn later() -> Int
@external(js, "./main.mjs", "answer")
pure fn fetch() -> Int
pub fn main() {{ assert fetch() == 73 }}
''')
        before = snapshot(root)
        p = sp.run([sys.argv[1], 'build', project, '--lib', 'lib', '--target', 'js', '-o', written, *options],
                   capture_output=True, timeout=5)
        assert p.returncode == 1 and b'JS input' in p.stderr, p
        made = set(snapshot(root)) - set(before)
        assert made and all(f.is_dir() for f in made)
        shutil.rmtree(min(made))
        assert before == snapshot(root)
        (root / 'later.mjs').unlink()
    use('./main.mjs')
    # The names in a source file start from its true folder.
    reject(str(root / 'jump') + '/../main.emel', host)
    # Only the program has copies next to it.
    (root / 'free.jsonl.modules').symlink_to(project.resolve())
    sp.run([sys.argv[1], 'build', project, '--lib', 'lib', '--target', 'js', '-o', root / 'free.mjs',
            '--opt-remarks', root / 'free.jsonl'], check=True, timeout=5)
    sp.run(['node', root / 'free.mjs'], check=True, timeout=5)
    main.write_text(unused)
    # A folder that nobody can list is still one on the way.
    mode = project.stat().st_mode
    project.chmod(0o311)
    try:
        for target in ['js', 'linux-arm64']:
            for folder in [src, src / 'missing' / '..']:
                before = snapshot(src)
                p = sp.run([sys.argv[1], 'build', main, '--lib', 'lib', '--target', target, '-o', folder / 'main.mjs'],
                           capture_output=True, timeout=5)
                assert p.returncode == 1 and before == snapshot(src), p
    finally:
        project.chmod(mode)
    # No step of a URL is without a meaning, also an empty one: `//..` is the folder itself.
    (project / 'main.mjs').write_text('')
    sp.run([sys.argv[1], 'build', project, '--lib', 'lib', '--target', 'js', '-o', project / 'main.mjs'], check=True, timeout=5)
    (root / 'other' / 'nested').mkdir(parents=True)
    (src / 'via').symlink_to((root / 'other' / 'nested').resolve())
    for target in ['js', 'linux-arm64']:
        sp.run([sys.argv[1], 'build', project, '--lib', 'lib', '--target', target, '-o', str(src / 'via') + '/../main.mjs'],
               check=True, timeout=5)
        (root / 'other' / 'main.mjs').unlink()
    (src / 'via').unlink()
    # The path of a folder deep in the copied tree, with a `..` for each of its parents, is too long for the system.
    use('./main.mjs')
    deep = src.joinpath(*['a-folder-in-a-row'] * 50)
    deep.mkdir(parents=True)
    reject(project, deep / 'app.mjs')
    reject(project, root / 'output.mjs', '--opt-remarks', deep / 'r.jsonl')
    p = sp.run([sys.argv[1], 'build', project, '--lib', 'lib', '--target', 'js', '-o', root / 'output.mjs', '--opt-remarks',
                str(src / 'new') + '/../../../later/../r.jsonl'], capture_output=True, timeout=5)
    assert p.returncode == 1 and b'whose JS modules' in p.stderr and not (src / 'r.jsonl').exists(), p
    # The same on the way up from a project deep in the copies of its own output.
    far = (root / 'far.mjs.modules').joinpath(*['a-folder-in-a-row'] * 48)
    shutil.copytree(src, far / 'src', ignore=lambda *_: ['a-folder-in-a-row'])
    shutil.copy(project / 'Pome.toml', far)
    reject(far, root / 'far.mjs')
    # A function of a dependency that this target cannot call names a file as well.
    user = root / 'user'
    (user / 'src').mkdir(parents=True)
    (user / 'Pome.toml').write_text('''[pome]
name = "example.org/user"
version = "1.0.0"
[dependencies]
"example.org/test" = "v1.0.0"
[replace]
"example.org/test" = { path = "../emela_project" }
''')
    (src / 'lib.emel').write_text('''@external(js, "./main.mjs", "answer")
pub pure fn unused() -> Int
pub fn ok() -> Int { 1 }
''')
    main.unlink()
    (user / 'src' / 'main.emel').write_text('import Test\npub fn main() { assert Test.ok() == 1 }\n')
    for target in ['js', 'linux-arm64', 'native']:
        reject(user, host, target=target)
    sp.run([sys.argv[1], 'build', user, '--lib', 'lib', '--target', 'js', '-o', root / 'user.mjs'], check=True, timeout=5)
    # Copy destination paths right at PATH_MAX (1021-1023 bytes) must still refuse symlinks and hardlinks.
    compiler = Path(sys.argv[1]).resolve()
    lib = Path('lib').resolve()
    host_bytes = host.read_bytes()
    origin = Path.cwd()
    for size in (1021, 1022, 1023):
        for kind in ('symlink', 'hardlink', 'regular'):
            with tempfile.TemporaryDirectory() as long_copy:
                os.chdir(long_copy)
                try:
                    prefix = 'x.modules/emela_project/'
                    rel = ('d' * 239 + '/') * 4
                    rel += 'h' * (size - len(prefix + rel) - 4) + '.mjs'
                    dest = Path(prefix + rel)
                    copied_src = Path('p') / rel
                    copied_src.parent.mkdir(parents=True)
                    dest.parent.mkdir(parents=True)
                    copied_src.write_bytes(host_bytes)
                    Path('p/main.emel').write_text(
                        '@external(js, "./' + rel + '", "answer")\npure fn fetch() -> Int\npub fn main() { assert fetch() == 73 }\n')
                    hand = Path('hand.mjs')
                    hand.write_bytes(b'// handwritten\n')
                    if kind == 'symlink':
                        dest.symlink_to(hand.resolve())
                    elif kind == 'hardlink':
                        os.link(hand, dest)
                    else:
                        dest.write_bytes(b'// old copy\n')
                    p = sp.run([compiler, 'build', 'p/main.emel', '--lib', lib, '--target', 'js', '-o', 'x'],
                               capture_output=True, timeout=10)
                    if kind == 'regular':
                        assert p.returncode == 0 and dest.read_bytes() == host_bytes, (size, kind, p)
                    else:
                        assert p.returncode == 1 and hand.read_bytes() == b'// handwritten\n', (size, kind, p)
                finally:
                    os.chdir(origin)
    # Output parents containing symlink/.. must resolve physically before checking copy destinations.
    for out in ('via/../x', './via//..//./x', 'via/../../real/x'):
        for kind in ('regular', 'symlink', 'hardlink', 'middle', 'dangling'):
            with tempfile.TemporaryDirectory() as parent_case:
                os.chdir(parent_case)
                try:
                    Path('p').mkdir()
                    Path('p/main.emel').write_text(
                        '@external(js, "./h.mjs", "answer")\npure fn fetch() -> Int\npub fn main() { assert fetch() == 73 }\n')
                    Path('p/h.mjs').write_bytes(host_bytes)
                    Path('real/sub').mkdir(parents=True)
                    Path('via').symlink_to('real/sub')
                    dest = Path('real/x.modules/emela_project/h.mjs')
                    hand = Path('hand.mjs')
                    missing = Path('missing')
                    if kind == 'middle':
                        Path('real/x.modules').mkdir()
                        dest.parent.symlink_to('../..')
                        hand = Path('h.mjs')
                    else:
                        dest.parent.mkdir(parents=True)
                        if kind == 'symlink':
                            dest.symlink_to(hand.resolve())
                        elif kind == 'dangling':
                            dest.symlink_to(missing.resolve())
                    hand.write_bytes(b'// handwritten\n')
                    if kind == 'hardlink':
                        os.link(hand, dest)
                    elif kind == 'regular':
                        dest.write_bytes(b'// old copy\n')
                    p = sp.run([compiler, 'build', 'p/main.emel', '--lib', lib, '--target', 'js', '-o', out],
                               capture_output=True, timeout=10)
                    if kind == 'regular':
                        assert p.returncode == 0 and dest.read_bytes() == host_bytes, (out, kind, p)
                    else:
                        assert p.returncode == 1 and hand.read_bytes() == b'// handwritten\n' and not missing.exists(), (out, kind, p)
                finally:
                    os.chdir(origin)
    for out_dir in ('via/..', 'via/../../real'):
        for kind in ('tree', 'shadow', 'regular'):
            with tempfile.TemporaryDirectory() as tree_case:
                os.chdir(tree_case)
                try:
                    Path('p/src/empty').mkdir(parents=True)
                    Path('p/Pome.toml').write_text('[pome]\nname = "example.org/app"\nversion = "1.0.0"\n')
                    Path('p/src/main.emel').write_text(
                        '@external(js, "./h.mjs", "answer")\npure fn fetch() -> Int\npub fn main() { assert fetch() == 73 }\n')
                    Path('p/src/h.mjs').write_bytes(host_bytes)
                    Path('real/sub').mkdir(parents=True)
                    Path('via').symlink_to('real/sub')
                    dest_dir = Path('real/main.mjs.modules/emela_project')
                    dest_dir.parent.mkdir()
                    if kind == 'tree':
                        dest_dir.symlink_to(Path('p/src/empty').resolve())
                    else:
                        dest_dir.mkdir()
                        (dest_dir / 'h.mjs').write_bytes(b'// old copy\n')
                        if kind == 'shadow':
                            Path('main.mjs.modules').symlink_to('real/sub')
                    p = sp.run([compiler, 'build', 'p', '--lib', lib, '--target', 'js', '--out-dir', out_dir],
                               capture_output=True, timeout=10)
                    if kind == 'tree':
                        assert p.returncode == 1 and not Path('p/src/empty/h.mjs').exists(), (out_dir, kind, p)
                    else:
                        assert p.returncode == 0 and (dest_dir / 'h.mjs').read_bytes() == host_bytes, (out_dir, kind, p)
                finally:
                    os.chdir(origin)
print('ok JS input protection')
