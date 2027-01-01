"""Regression tests for bench/run. Run with python3 bench/test_run.py."""

import contextlib
import io
from pathlib import Path
import runpy
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch


runner = runpy.run_path(str(Path(__file__).with_name('run')))
GOOD = 'right: True\nvalue: 42\n'
BAD = 'right: False\nvalue: 42\n'


def result(out=GOOD, code=0, user=0.5):
    used = SimpleNamespace(ru_utime=user, ru_stime=0, ru_maxrss=123)
    return runner['Run'](code, used, user, out.encode(), b'')


class RunnerTest(unittest.TestCase):
    def test_checks_are_required_even_for_matching_answers(self):
        for text in ['', 'value: 42\n', BAD, 'right: maybe\n', GOOD + BAD, 'right: True!\n']:
            for expected in [None, text]:
                with self.subTest(out=text, expected=expected):
                    state, _ = runner['compared'](result(text), expected, False)
                    self.assertEqual(state, 'wrong')
        self.assertEqual(runner['compared'](result(), BAD, False)[0], 'wrong')
        self.assertEqual(runner['compared'](result(GOOD * 2), GOOD * 2, False), ('ok', None))

    def test_ruby_has_its_own_output_format(self):
        self.assertEqual(runner['compared'](result('value: 42\n'), GOOD, True), ('ok', None))
        self.assertEqual(runner['compared'](result('value: 41\n'), GOOD, True)[0], 'wrong')

    def test_all_runs_must_agree_even_without_a_reference(self):
        runs = [result(), result(), result(GOOD.replace('42', '41'))]
        self.assertEqual(runner['record'](runs, None, 10, False)['state'], 'wrong')
        self.assertEqual(runner['record']([result(BAD), result()], GOOD, 10, False)['state'], 'wrong')

    def test_a_slow_last_run_cannot_be_reported_as_a_success(self):
        runs = [result(), result(), result('', code=None, user=10.2)]
        row = runner['record'](runs, GOOD, 10, False)
        self.assertEqual((row['state'], row['seconds']), ('over', 10))

    def test_only_the_platforms_have_machine_code(self):
        def title(target):
            row = {'target': target, 'area': 'sort', 'name': 'heap', 'size': 9, 'compiler': 'now',
                   **runner['record']([result()], GOOD, 10, False)}
            return runner['tables_of'](target, [row])[0]

        self.assertEqual(title('linux-arm64'), '## machine code, linux-arm64')
        self.assertEqual(title('native'), '## native, by way of C')
        # `native` had this name before, and old files with results still have it.
        self.assertEqual(title('c'), '## c')

    def test_ruby_is_compared_with_machine_code(self):
        for targets, is_right in [('native', False), ('js,machine', True), (runner['HOST'], True)]:
            words = ['bench/run', '--ruby', '.', '--targets', targets]
            with self.subTest(targets=targets), patch('sys.argv', words):
                if is_right:
                    self.assertEqual(runner['arguments']().targets, targets)
                else:
                    with contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
                        runner['arguments']()

    def test_invalid_results_do_not_replace_the_reference(self):
        write = runner['write_expected']
        with tempfile.TemporaryDirectory() as root, patch.dict(write.__globals__, HERE=root):
            folder = Path(root, 'sample')
            folder.mkdir()
            expected = folder / 'expected.txt'
            expected.write_text('previous results')
            for output in [BAD, GOOD + BAD, '', None, 'right: True']:
                programs = SimpleNamespace(reference='v1', lists={'sample': [('first', 1, 20)]},
                                           official_output=lambda *_: output, refused={})
                with contextlib.redirect_stderr(io.StringIO()):
                    self.assertEqual(write(programs, ['sample']), 1)
                self.assertEqual(expected.read_text(), 'previous results')
            programs.official_output = lambda *_: GOOD
            with contextlib.redirect_stderr(io.StringIO()):
                self.assertEqual(write(programs, ['sample']), 0)
            self.assertEqual(runner['outputs_in'](expected.read_text()), {('first', 1): GOOD})


if __name__ == '__main__':
    unittest.main()
