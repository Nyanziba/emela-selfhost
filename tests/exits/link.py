"""Diagnose invalid host declarations and run a relocated project."""
from pathlib import Path
import os
import subprocess as sp
import sys
import tempfile

def compile_js(src, out, cwd=None, env=None):
    return sp.run([Path(sys.argv[1]).resolve(), 'build', src, '--lib', Path('lib').resolve(),
                   '--target', 'js', '-o', out], cwd=cwd, env=env, capture_output=True, timeout=30)

with tempfile.TemporaryDirectory(dir='build/exits') as tmp:
    root = Path(tmp)
    src = root / 'main.emel'
    out = root / 'main.mjs'
    for code, text in [
        ('E5001', '@external(c, "f")\nfn f() -> Int uses {}\nfn main() { f() }'),
        ('E5103', '@export(js, "main")\nfn f() { 1 }\nfn main() { 1 }'),
        ('E5103', '@export(js, "f")\n@export(js, "f")\nfn f() { 1 }'),
        ('E5101', '@export(js, "f")\nfn f(x: Option[Int]) -> Option[Int] { x }'),
        ('E5101', 'type Rec(i: Int)\n@export(js, "f")\nfn f(x: Rec) -> Int { x.i }'),
        ('E1301', '@export(js, "default")\nfn f() -> Int { 1 }'),
        ('E1301', '@export(js, "x", "f")\nfn f() -> Int { 1 }'),
        ('E4301', 'error Missing(i: Int)\n@export(js, "f")\nfn f() -> Int fails Missing { fail Missing(1) }'),
    ]:
        src.write_text(text + '\n')
        p = compile_js(src, out)
        assert p.returncode and code.encode() in p.stderr, (text, p)
    project = root / 'project'
    folder = project / 'src'
    folder.mkdir(parents=True)
    (project / 'Pome.toml').write_text('[pome]\nname = "example.org/test"\nversion = "1.0.0"\n')
    (folder / 'main.emel').write_text('''@external(js, "./some#file.mjs", "lookup")
pure fn lookup() -> Int
@export(js, "example")
pub fn example() -> Int { lookup() }
''')
    (folder / 'some#file.mjs').write_text("export {lookup} from './sibling.mjs';\n")
    (folder / 'sibling.mjs').write_text("export const lookup = () => 73;\n")
    target = root / 'output'
    p = compile_js(project, target / 'main.mjs')
    assert p.returncode == 0, p
    assert compile_js(project, target / 'main.mjs').returncode == 0
    dest = target / 'main.mjs.modules' / 'emela_project' / 'sibling.mjs'
    os.utime(dest, (1000000000, 1000000000))
    assert compile_js(project, target / 'main.mjs').returncode == 0
    assert dest.stat().st_mtime == 1000000000
    sibling = folder / 'sibling.mjs'
    sibling.write_text("export const lookup = () => 74;\n")
    assert compile_js(project, target / 'main.mjs').returncode == 0
    original = sibling.read_bytes()
    assert dest.read_bytes() == original
    dest.unlink()
    dest.mkdir()
    assert compile_js(project, target / 'main.mjs').returncode == 1
    dest.rmdir()
    os.link(folder / 'some#file.mjs', dest)
    assert compile_js(project, target / 'main.mjs').returncode == 1
    assert (folder / 'some#file.mjs').read_text() == "export {lookup} from './sibling.mjs';\n"
    dest.unlink()
    dest.symlink_to(folder.resolve() / 'sibling.mjs')
    assert compile_js(project, target / 'main.mjs').returncode == 1
    assert (folder / 'sibling.mjs').read_bytes() == original
    dest.unlink()
    dest.write_bytes(original)
    relocated = root / 'moved'
    target.rename(relocated)
    project.rename(root / 'old')
    assert not list(relocated.rglob('*.emel'))
    sp.run(['node', '--input-type=module', '-e', '''
import assert from "node:assert/strict";
import * as m from "./main.mjs";
assert.deepEqual(Object.keys(m),["example"]);
assert.equal(m.example(),74);
'''], cwd=relocated, check=True)
    outside = root / 'outside #%.mjs'
    outside.write_text("export {answer} from './side.mjs';\n")
    (root / 'side.mjs').write_text("export const answer = () => 73;\n")
    project = root / 'old'
    source = project / 'src' / 'main.emel'
    source.write_text('''@external(js, "../../outside #%.mjs", "answer")
pure fn fetch() -> Int
pub fn main() { assert fetch() == 73 }
''')
    for input_path in (project, source):
        for name in (os.path.relpath(input_path), input_path.resolve()):
            out = root.resolve() / 'outside' / 'main.mjs'
            p = compile_js(name, out)
            assert p.returncode == 0, p
            sp.run(['node', out], cwd=relocated, check=True, timeout=10)
            assert not (out.parent / 'main.mjs.modules').exists()
    nested = source.parent / 'nested'
    nested.mkdir()
    p = compile_js('../main.emel', out, cwd=nested)
    assert p.returncode == 0, p
    sp.run(['node', out], cwd=relocated, check=True, timeout=10)
    # Nobody has to be able to list the folders above the working directory.
    mode = project.stat().st_mode
    try:
        project.chmod(0o311)
        for name in ('main.emel', source.resolve()):
            p = compile_js(name, out, cwd=source.parent)
            assert p.returncode == 0, p
            sp.run(['node', out], cwd=relocated, check=True, timeout=10)
    finally:
        project.chmod(mode)
    # A link to a folder can lead to another one later: the program has the folder's own name.
    sub = root / 'real' / 'sub'
    sub.mkdir(parents=True)
    (sub / 'main.emel').write_text('''@external(js, "../host.mjs", "answer")
pure fn fetch() -> Int
pub fn main() { assert fetch() == 73 }
''')
    (sub.parent / 'host.mjs').write_text('export const answer = () => 73;')
    links = [root / name for name in 'abcdefgh']
    for link in links:
        link.symlink_to('real')
    assert compile_js('main.emel', out, cwd=sub).returncode == 0
    for link in links:
        link.unlink()
    sp.run(['node', out], check=True, timeout=10)
    # The names in a project or in a source file start from the true folder of that: after a link, a `..` is not the
    # folder before it.
    place = root / 'plac\u00e9 1'
    for folder, value in [(place / 'project', 73), (place / 'helper', 73), (root / 'helper', 99)]:
        (folder / 'src').mkdir(parents=True)
        (folder / 'Pome.toml').write_text(f'[pome]\nname = "example.org/{folder.name}"\nversion = "1.0.0"\n')
        (folder / 'src' / 'lib.emel').write_text(f'pub fn value() -> Int {{\n  {value}\n}}\n')
        (folder / 'src' / 'host.mjs').write_text(f'export const answer = () => {value};')
    with (place / 'project' / 'Pome.toml').open('a') as f:
        f.write('''[dependencies]
"example.org/helper" = "v1.0.0"
[replace]
"example.org/helper" = { path = "../helper" }
''')
    (place / 'project' / 'src' / 'main.emel').write_text('''import Helper
@external(js, "./host.mjs", "answer")
pure fn fetch() -> Int
pub fn main() { assert fetch() + Helper.value() == 146 }
''')
    (place / 'project' / 'src' / 'deep').mkdir()
    (root / 'host.mjs').write_text('export const answer = () => 99;')
    (root / 'near').symlink_to(f'{place.name}/project')
    (root / 'deep').symlink_to((place / 'project' / 'src' / 'deep').resolve())
    (place / 'project' / 'src' / 'alone.emel').write_text('''@external(js, "./host.mjs", "answer")
pure fn fetch() -> Int
@external(js, "../../beside.mjs", "answer")
pure fn beside() -> Int
pub fn main() { assert fetch() + beside() == 146 }
''')
    (place / 'beside.mjs').write_text('export const answer = () => 73;')
    mode = place.stat().st_mode
    for can_list in (True, False):
        try:
            if not can_list:
                place.chmod(0o311)
            for name in ['near', 'near/', 'deep/../..', 'deep/../../Pome.toml', root.resolve() / 'near',
                         'deep/../alone.emel', 'near/src/alone.emel', root.resolve() / 'deep/../alone.emel']:
                p = compile_js(name, 'linked.mjs', cwd=root)
                assert p.returncode == 0, p
                sp.run(['node', root / 'linked.mjs'], check=True, timeout=10)
            if not can_list:
                # Minimal PATH (no /usr/bin/od) still resolves the real folder under an unlistable parent.
                p = compile_js('deep/../alone.emel', 'linked.mjs', cwd=root, env={'PATH': '/bin'})
                assert p.returncode == 0 and b'command not found' not in p.stderr, p
                sp.run(['node', root / 'linked.mjs'], check=True, timeout=10)
        finally:
            place.chmod(mode)
    # Long path whose naive `..` candidate exceeds 1024 bytes still resolves the real folder and protects its input.
    with tempfile.TemporaryDirectory() as long_tmp:
        lt = Path(long_tmp)
        locked = lt / 'locked'
        long_proj = locked / ('p' * 128) / 'src'
        (long_proj / 'deep').mkdir(parents=True)
        (long_proj / 'host.mjs').write_text('export const answer = () => 73;')
        (long_proj / 'main.emel').write_text('''@external(js, "./host.mjs", "answer")
pure fn fetch() -> Int
pub fn main() { assert fetch() == 73 }
''')
        via_dir = lt / ('d' * 225) / ('d' * 225) / ('d' * 225) / ('d' * 225)
        via_dir.mkdir(parents=True)
        (via_dir / 'host.mjs').write_text('export const answer = () => 99;')
        via_link = via_dir / 'via'
        via_link.symlink_to(os.path.relpath(long_proj / 'deep', via_dir))
        entry = os.path.relpath(via_link, lt) + '/../main.emel'
        locked.chmod(0o311)
        try:
            p = compile_js(entry, lt / 'out.mjs', cwd=lt)
            assert p.returncode == 0, p
            sp.run(['node', lt / 'out.mjs'], check=True, timeout=10)
            p = compile_js(entry, long_proj / 'host.mjs', cwd=lt)
            assert p.returncode == 1 and (long_proj / 'host.mjs').read_text() == 'export const answer = () => 73;', p
        finally:
            locked.chmod(0o755)
    # A second executable must leave the first one's relative imports alone.
    for n in [73, 74, 75]:
        directory = root / str(n)
        directory.mkdir()
        source = directory / 'main.emel'
        source.write_text(f'''@external(js, "./host.mjs", "answer")
pure fn fetch() -> Int
pub fn main() {{ assert fetch() == {n} }}
''')
        (directory / 'host.mjs').write_text(f'export const answer = () => {n};')
        first, second = 'a #%.mjs', 'b\t\r\n.mjs'
        assert compile_js(source, root / (second if n == 74 else first)).returncode == 0
        for program in ([first] if n == 73 else [first, second]):
            sp.run(['node', root / program], check=True, timeout=5)
print('ok host linking')
