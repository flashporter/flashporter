'''Tests of controls_report.py's edges: the pause key on Select or Start, spare buttons running out,
labels and the mouse, the summary lines, finding the games (games.txt, port.json folders) and the
batch and --apply command lines (2026-12-19). The expected values are what the code does today.

    python tools/tests/test_controls_cli_edges.py
'''

import contextlib
import io
import json
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import controls_report


NL = chr(10)

REPORT = {
    'game': 'demo',
    'observed': {
        'files': 2,
        'script_keys': ['W', 'P'],
        'label_keys': ['Q'],
        'mouse_events': 1,
        'keyboard_events': 3,
    },
    'recommendation': {
        'confidence': 'medium',
        'rationale': ['first reason', 'second reason'],
        'uncovered_keys': ['Q'],
    },
    'warnings': ['warning one'],
}
SUMMARY = NL.join([
    'demo: 2 files, keys: P, Q, W',
    '  mouse events: 1, keyboard handlers: 3',
    '  confidence: medium',
    '  - first reason',
    '  - second reason',
    '  ! warning one',
])


def report_json(value):
    return json.dumps(value, indent=2, ensure_ascii=False) + NL


def run_main(argv):
    out, err = io.StringIO(), io.StringIO()
    with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
        code = controls_report.main(argv)
    return code, out.getvalue(), err.getvalue()


class RecommendEdgesTest(unittest.TestCase):
    def test_wasd_only_maps_the_dpad(self):
        report = controls_report.recommend(['W', 'A', 'S', 'D'], [], [], False)
        rows = {row[0]: row[1] for row in report['keys']}
        for direction, letter in controls_report.WASD.items():
            self.assertEqual(rows[direction], controls_report.key_code(letter))
        self.assertEqual(
            report['rationale'][0],
            'No arrow key found: the D-pad sends WASD (A, D, S, W).',
        )
        self.assertEqual(report['touch'], {})

    def test_pause_key_goes_to_select(self):
        base = [['B%d' % index, None, None, None] for index in range(13)]
        with mock.patch.multiple(
                controls_report,
                DEFAULT_KEYS=base,
                ACTION_KEYS=[],
                PAUSE_KEYS=['P']):
            report = controls_report.recommend(['P'], [], [], False)
        self.assertEqual(
            report['keys'][-1],
            ['SELECT', controls_report.key_code('P'), None, None],
        )
        self.assertEqual(
            report['rationale'][0],
            'P (pause) is not in the default mapping: SELECT.',
        )

    def test_pause_key_goes_to_start_when_select_is_a_late_row(self):
        base = [['B%d' % index, None, None, None] for index in range(13)]
        base.append(['SELECT', None, None, None])
        with mock.patch.multiple(
                controls_report,
                DEFAULT_KEYS=base,
                ACTION_KEYS=[],
                PAUSE_KEYS=['P']):
            report = controls_report.recommend(['P'], [], [], False)
        self.assertEqual(
            report['keys'][-1],
            ['START', controls_report.key_code('P'), None, None],
        )
        self.assertEqual(
            report['rationale'][0],
            'P (pause) is not in the default mapping: START.',
        )

    def test_spare_buttons_exhaust_and_list_uncovered_keys(self):
        base = [['B%d' % index, None, None, None] for index in range(13)]
        found = ['Q', 'E', 'T', 'U', 'I', 'O', 'G', 'H', 'J', 'K']
        code_names = {controls_report.key_code(key): key for key in found}
        with mock.patch.multiple(
                controls_report,
                DEFAULT_KEYS=base,
                ACTION_KEYS=[],
                PAUSE_KEYS=[],
                CODE_NAMES=code_names):
            report = controls_report.recommend(
                found, [], [], False, counts={key: 0 for key in found})
        spare = ['ZL', 'ZR', 'A', 'B', 'X', 'Y', 'L', 'R']
        added = report['keys'][len(base):]
        self.assertEqual([row[0] for row in added], spare)
        self.assertEqual(
            [row[1] for row in added],
            [controls_report.key_code(key) for key in sorted(found)[:8]],
        )
        self.assertEqual(report['uncovered_keys'], ['T', 'U'])
        self.assertEqual(
            report['rationale'][-1],
            'Not put on a button (no free one): T, U.',
        )
        self.assertFalse(report['default_covers_all'])

    def test_label_only_confidence_and_mouse_touch(self):
        medium = controls_report.recommend(['W'], [], ['W'], True)
        self.assertEqual(medium['confidence'], 'medium')
        self.assertIn(
            'Some keys come from visible text (W): confirm them in the game.',
            medium['rationale'],
        )
        self.assertEqual(medium['touch'], {'click_on_release': []})
        high = controls_report.recommend(['W', 'A'], ['W'], ['W'], False)
        self.assertEqual(high['confidence'], 'high')
        self.assertEqual(high['touch'], {})
        low = controls_report.recommend([], [], [], True)
        self.assertEqual(low['confidence'], 'low')
        self.assertEqual(low['touch'], {'click_on_release': []})


class SummaryAndBatchGamesTest(unittest.TestCase):
    def test_summary_exact_lines(self):
        self.assertEqual(controls_report.summary(REPORT), SUMMARY)

    def test_games_txt_comments_and_existing_folders(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            for name in ('Alpha', 'Beta'):
                (folder / name).mkdir()
            (folder / 'games.txt').write_text(
                NL.join(['# comment', '', 'Alpha', 'Beta', 'Missing']) + NL,
                encoding='utf-8')
            self.assertEqual(
                controls_report.batch_games(folder),
                [folder / 'Alpha', folder / 'Beta'],
            )

    def test_flashporter_games_txt_when_root_listing_is_absent(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            (folder / 'Gamma').mkdir()
            (folder / 'flashporter').mkdir()
            (folder / 'flashporter' / 'games.txt').write_text(
                'Gamma' + NL, encoding='utf-8')
            self.assertEqual(
                controls_report.batch_games(folder),
                [folder / 'Gamma'],
            )

    def test_subfolder_fallback_uses_sorted_port_json_folders(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            for name in ('b', 'a', 'c'):
                (folder / name).mkdir()
            (folder / 'a' / 'port.json').write_text('{}', encoding='utf-8')
            (folder / 'b' / 'port.json').write_text('{}', encoding='utf-8')
            self.assertEqual(
                controls_report.batch_games(folder),
                [folder / 'a', folder / 'b'],
            )


class CliFixturesTest(unittest.TestCase):
    def make_game(self, port=None):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        root = Path(tmp.name) / 'game'
        root.mkdir()
        root = root.resolve()
        (root / 'port.json').write_text(
            json.dumps(port or {'name': 'demo'}) + NL,
            encoding='utf-8',
        )
        return root

    def make_batch_folder(self, names):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        folder = Path(tmp.name).resolve()
        for name in names:
            (folder / name).mkdir()
        (folder / 'games.txt').write_text(
            NL.join(names) + NL, encoding='utf-8')
        return folder

    def test_cli_fixture_1_single_game_report(self):
        root = self.make_game()
        out = root / 'build' / 'controls.json'
        with mock.patch.object(controls_report, 'analyze', return_value=REPORT):
            code, stdout, stderr = run_main(
                ['--game', str(root), '--out', str(out)])
        self.assertEqual(code, 0)
        self.assertEqual(stderr, '')
        self.assertEqual(
            stdout,
            f'{SUMMARY}{NL}report: {out}{NL}(nothing written to port.json: --apply does that){NL}',
        )
        self.assertEqual(
            out.read_text(encoding='utf-8'),
            report_json(REPORT),
        )

    def test_cli_fixture_2_batch_writes_reports_and_returns_one_for_missing_source(self):
        folder = self.make_batch_folder(['Good', 'Missing'])
        out_dir = folder / 'reports'

        def fake_analyze(game, include_library=False):
            if game.name == 'Missing':
                raise SystemExit('no source')
            return REPORT

        with mock.patch.object(
                controls_report, 'analyze', side_effect=fake_analyze):
            code, stdout, stderr = run_main(
                ['--batch', str(folder), '--out-dir', str(out_dir)])
        expected_games = [
            {
                'game': 'demo',
                'report': 'demo.json',
                'confidence': 'medium',
                'detected_keys': ['P', 'Q', 'W'],
                'uncovered_keys': ['Q'],
                'mouse_events': 1,
                'warnings': ['warning one'],
            },
            {'game': 'Missing', 'error': 'no source'},
        ]
        expected_index = {
            'schema_version': 1,
            'folder': str(folder),
            'games': expected_games,
        }
        self.assertEqual(code, 1)
        self.assertEqual(
            stdout,
            f'{SUMMARY}{NL}{NL}1 game(s) reported in {out_dir}, 1 error(s){NL}',
        )
        self.assertEqual(stderr, 'ERROR Missing: no source' + NL)
        self.assertEqual(
            (out_dir / 'index.json').read_text(encoding='utf-8'),
            report_json(expected_index),
        )
        self.assertEqual(
            (out_dir / 'demo.json').read_text(encoding='utf-8'),
            report_json(REPORT),
        )

    def test_cli_fixture_3_batch_all_reported_returns_zero(self):
        folder = self.make_batch_folder(['Good'])
        out_dir = folder / 'reports'
        with mock.patch.object(controls_report, 'analyze', return_value=REPORT):
            code, stdout, stderr = run_main(
                ['--batch', str(folder), '--out-dir', str(out_dir)])
        expected_index = {
            'schema_version': 1,
            'folder': str(folder),
            'games': [
                {
                    'game': 'demo',
                    'report': 'demo.json',
                    'confidence': 'medium',
                    'detected_keys': ['P', 'Q', 'W'],
                    'uncovered_keys': ['Q'],
                    'mouse_events': 1,
                    'warnings': ['warning one'],
                },
            ],
        }
        self.assertEqual(code, 0)
        self.assertEqual(
            stdout,
            f'{SUMMARY}{NL}{NL}1 game(s) reported in {out_dir}, 0 error(s){NL}',
        )
        self.assertEqual(stderr, '')
        self.assertEqual(
            (out_dir / 'index.json').read_text(encoding='utf-8'),
            report_json(expected_index),
        )

    def test_cli_fixture_4_empty_batch_writes_empty_index(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        folder = Path(tmp.name).resolve()
        out_dir = folder / 'reports'
        code, stdout, stderr = run_main(
            ['--batch', str(folder), '--out-dir', str(out_dir)])
        expected_index = {
            'schema_version': 1,
            'folder': str(folder),
            'games': [],
        }
        self.assertEqual(code, 0)
        self.assertEqual(
            stdout,
            f'0 game(s) reported in {out_dir}, 0 error(s){NL}',
        )
        self.assertEqual(stderr, '')
        self.assertEqual(
            (out_dir / 'index.json').read_text(encoding='utf-8'),
            report_json(expected_index),
        )

    def test_cli_fixture_5_apply_dry_run_leaves_port_json_and_prints_would_change(self):
        root = self.make_game({'name': 'demo', 'keys': {'jump': 'Z'}})
        port = root / 'port.json'
        before = port.read_text(encoding='utf-8')
        out = root / 'build' / 'controls.json'
        with mock.patch.object(controls_report, 'analyze', return_value=REPORT):
            with mock.patch.object(
                    controls_report, 'apply_recommendation',
                    return_value=True) as apply:
                code, stdout, stderr = run_main([
                    '--game', str(root), '--apply', '--dry-run',
                    '--out', str(out),
                ])
        self.assertEqual(code, 0)
        self.assertEqual(stderr, '')
        self.assertEqual(
            stdout,
            f'{SUMMARY}{NL}report: {out}{NL}port.json would change{NL}',
        )
        self.assertEqual(port.read_text(encoding='utf-8'), before)
        apply.assert_called_once_with(root, REPORT, dry_run=True)


if __name__ == '__main__':
    unittest.main()
